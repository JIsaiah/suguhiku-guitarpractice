#include "AudioExport.h"
#include "../Text.h"

#ifdef _WIN32
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
 #include <shlobj.h>
 #include <knownfolders.h>
 #include <mfapi.h>
 #include <mfidl.h>
 #include <mfreadwrite.h>
 #include <mferror.h>
 #pragma comment (lib, "mfplat.lib")
 #pragma comment (lib, "mfreadwrite.lib")
 #pragma comment (lib, "mfuuid.lib")
 #pragma comment (lib, "mf.lib")
 #pragma comment (lib, "shell32.lib")
 #pragma comment (lib, "ole32.lib")
#endif

juce::File AudioExport::downloadsFolder()
{
   #ifdef _WIN32
    PWSTR path = nullptr;
    if (SUCCEEDED (SHGetKnownFolderPath (FOLDERID_Downloads, 0, nullptr, &path)) && path != nullptr)
    {
        const juce::File folder { juce::String (path) };
        CoTaskMemFree (path);
        if (folder.isDirectory())
            return folder;
    }
   #endif
    return juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Downloads");
}

bool AudioExport::writeWav (const juce::AudioBuffer<float>& buffer, int start, int length, double sampleRate,
                            const juce::File& file, juce::String& error)
{
    file.deleteFile();
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
    if (! static_cast<juce::FileOutputStream&> (*stream).openedOk())
    {
        error = "ファイルを作れませんでした: "_jp + file.getFullPathName();
        return false;
    }

    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}
                                                   .withSampleRate (sampleRate)
                                                   .withNumChannels (buffer.getNumChannels())
                                                   .withBitsPerSample (24));
    if (writer == nullptr || ! writer->writeFromAudioSampleBuffer (buffer, start, length))
    {
        error = "wav を書けませんでした"_jp;
        writer.reset();
        file.deleteFile();
        return false;
    }
    return true;
}

#ifdef _WIN32
namespace
{
    template <typename T>
    struct ComPtr
    {
        T* p = nullptr;
        ~ComPtr() { if (p != nullptr) p->Release(); }
        T** operator&() { return &p; }
        T* operator->() const { return p; }
        operator T*() const { return p; }
    };

    // MP3 のエンコーダーが出せる形のうち、サンプルレート・チャンネル数が合い、いちばん音のよい (ビットレートの高い) もの
    bool findMp3OutputType (UINT32 sampleRate, UINT32 channels, IMFMediaType** result)
    {
        ComPtr<IMFCollection> types;
        if (FAILED (MFTranscodeGetAudioOutputAvailableTypes (MFAudioFormat_MP3, MFT_ENUM_FLAG_ALL, nullptr, &types)))
            return false;

        DWORD count = 0;
        types->GetElementCount (&count);
        UINT32 bestBytes = 0;
        IMFMediaType* best = nullptr;
        for (DWORD i = 0; i < count; ++i)
        {
            ComPtr<IUnknown> unknown;
            if (FAILED (types->GetElement (i, &unknown)))
                continue;
            ComPtr<IMFMediaType> type;
            if (FAILED (unknown->QueryInterface (IID_PPV_ARGS (&type))))
                continue;
            UINT32 rate = 0, ch = 0, bytes = 0;
            type->GetUINT32 (MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate);
            type->GetUINT32 (MF_MT_AUDIO_NUM_CHANNELS, &ch);
            type->GetUINT32 (MF_MT_AUDIO_AVG_BYTES_PER_SECOND, &bytes);
            if (rate == sampleRate && ch == channels && bytes > bestBytes)
            {
                if (best != nullptr)
                    best->Release();
                best = type.p;
                best->AddRef();
                bestBytes = bytes;
            }
        }
        *result = best;
        return best != nullptr;
    }
}
#endif

bool AudioExport::writeMp3 (const juce::AudioBuffer<float>& source, int start, int length, double sampleRate,
                            const juce::File& file, juce::String& error)
{
   #ifdef _WIN32
    // MP3 で書けるサンプルレートにそろえる
    juce::AudioBuffer<float> converted;
    const juce::AudioBuffer<float>* buffer = &source;
    auto rate = (UINT32) juce::roundToInt (sampleRate);
    if (rate != 32000 && rate != 44100 && rate != 48000)
    {
        const auto ratio = sampleRate / 48000.0;
        const auto outLength = (int) std::floor ((double) length / ratio);
        converted.setSize (2, outLength);
        for (int ch = 0; ch < 2; ++ch)
        {
            juce::WindowedSincInterpolator interpolator;
            interpolator.process (ratio, source.getReadPointer (juce::jmin (ch, source.getNumChannels() - 1), start),
                                  converted.getWritePointer (ch), outLength);
        }
        buffer = &converted;
        start = 0;
        length = outLength;
        rate = 48000;
    }
    const UINT32 channels = 2;

    const auto comResult = CoInitializeEx (nullptr, COINIT_MULTITHREADED);   // メッセージスレッドは初期化済み (S_FALSE か RPC_E_CHANGED_MODE)
    if (FAILED (MFStartup (MF_VERSION, MFSTARTUP_LITE)))
    {
        error = "Windows の音の書き出しの仕組み (Media Foundation) が使えません"_jp;
        if (SUCCEEDED (comResult)) CoUninitialize();
        return false;
    }

    bool ok = false;
    file.deleteFile();
    {
        ComPtr<IMFMediaType> outputType;
        ComPtr<IMFAttributes> attributes;
        ComPtr<IMFSinkWriter> writer;
        ComPtr<IMFMediaType> inputType;
        DWORD stream = 0;

        HRESULT hr = findMp3OutputType (rate, channels, &outputType) ? S_OK : E_FAIL;
        if (FAILED (hr))
            error = "この PC には MP3 のエンコーダーがありません"_jp;

        if (SUCCEEDED (hr)) hr = MFCreateAttributes (&attributes, 1);
        if (SUCCEEDED (hr)) hr = attributes->SetGUID (MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MP3);
        if (SUCCEEDED (hr)) hr = MFCreateSinkWriterFromURL (file.getFullPathName().toWideCharPointer(), nullptr, attributes, &writer);
        if (SUCCEEDED (hr)) hr = writer->AddStream (outputType, &stream);

        if (SUCCEEDED (hr)) hr = MFCreateMediaType (&inputType);
        if (SUCCEEDED (hr))
        {
            inputType->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Audio);
            inputType->SetGUID (MF_MT_SUBTYPE, MFAudioFormat_PCM);
            inputType->SetUINT32 (MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
            inputType->SetUINT32 (MF_MT_AUDIO_SAMPLES_PER_SECOND, rate);
            inputType->SetUINT32 (MF_MT_AUDIO_NUM_CHANNELS, channels);
            inputType->SetUINT32 (MF_MT_AUDIO_BLOCK_ALIGNMENT, channels * 2);
            inputType->SetUINT32 (MF_MT_AUDIO_AVG_BYTES_PER_SECOND, rate * channels * 2);
            inputType->SetUINT32 (MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE);
            hr = writer->SetInputMediaType (stream, inputType, nullptr);
        }
        if (SUCCEEDED (hr)) hr = writer->BeginWriting();

        // 16 bit の PCM にして、4096 サンプルずつ渡す
        constexpr int chunk = 4096;
        const auto* left = buffer->getReadPointer (0);
        const auto* right = buffer->getReadPointer (buffer->getNumChannels() > 1 ? 1 : 0);
        for (int done = 0; SUCCEEDED (hr) && done < length; done += chunk)
        {
            const int frames = juce::jmin (chunk, length - done);
            const DWORD bytes = (DWORD) frames * channels * 2;
            ComPtr<IMFMediaBuffer> media;
            ComPtr<IMFSample> sample;
            hr = MFCreateMemoryBuffer (bytes, &media);
            BYTE* data = nullptr;
            if (SUCCEEDED (hr)) hr = media->Lock (&data, nullptr, nullptr);
            if (SUCCEEDED (hr))
            {
                auto* out = reinterpret_cast<juce::int16*> (data);
                const auto toInt16 = [] (float v) { return (juce::int16) juce::roundToInt (juce::jlimit (-1.0f, 1.0f, v) * 32767.0f); };
                for (int i = 0; i < frames; ++i)
                {
                    out[i * 2]     = toInt16 (left[start + done + i]);
                    out[i * 2 + 1] = toInt16 (right[start + done + i]);
                }
                media->Unlock();
                hr = media->SetCurrentLength (bytes);
            }
            if (SUCCEEDED (hr)) hr = MFCreateSample (&sample);
            if (SUCCEEDED (hr)) hr = sample->AddBuffer (media);
            if (SUCCEEDED (hr)) hr = sample->SetSampleTime ((LONGLONG) ((double) done * 1.0e7 / rate));
            if (SUCCEEDED (hr)) hr = sample->SetSampleDuration ((LONGLONG) ((double) frames * 1.0e7 / rate));
            if (SUCCEEDED (hr)) hr = writer->WriteSample (stream, sample);
        }

        if (SUCCEEDED (hr)) hr = writer->Finalize();
        ok = SUCCEEDED (hr);
        if (! ok && error.isEmpty())
            error = "mp3 を書けませんでした 0x"_jp + juce::String::toHexString ((int) hr);
    }

    MFShutdown();
    if (SUCCEEDED (comResult))
        CoUninitialize();
    if (! ok)
        file.deleteFile();
    return ok;
   #else
    juce::ignoreUnused (source, start, length, sampleRate, file);
    error = "この OS では mp3 を書けません"_jp;
    return false;
   #endif
}
