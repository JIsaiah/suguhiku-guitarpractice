#include "ProcessAudioCapture.h"
#include "../Text.h"

#ifdef _WIN32
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
 #include <tlhelp32.h>
 #include <mmdeviceapi.h>
 #include <audioclient.h>
 #include <audioclientactivationparams.h>
 #pragma comment (lib, "mmdevapi.lib")
 #pragma comment (lib, "ole32.lib")

namespace
{
    // ActivateAudioInterfaceAsync の「できた」の知らせを受け取る係。
    // 知らせは Windows の別のスレッドから来るので、どのスレッドから呼ばれてもよい印 (IAgileObject) を付ける
    class ActivationHandler final : public IActivateAudioInterfaceCompletionHandler,
                                    public IAgileObject
    {
    public:
        HANDLE done = CreateEventW (nullptr, TRUE, FALSE, nullptr);
        HRESULT result = E_FAIL;
        IAudioClient* client = nullptr;

        ~ActivationHandler() { CloseHandle (done); }

        HRESULT STDMETHODCALLTYPE QueryInterface (REFIID id, void** out) override
        {
            if (id == __uuidof (IUnknown) || id == __uuidof (IActivateAudioInterfaceCompletionHandler))
                *out = static_cast<IActivateAudioInterfaceCompletionHandler*> (this);
            else if (id == __uuidof (IAgileObject))
                *out = static_cast<IAgileObject*> (this);
            else
            {
                *out = nullptr;
                return E_NOINTERFACE;
            }
            AddRef();
            return S_OK;
        }
        ULONG STDMETHODCALLTYPE AddRef() override  { return (ULONG) ++refs; }
        ULONG STDMETHODCALLTYPE Release() override
        {
            const auto left = --refs;
            if (left == 0)
                delete this;
            return (ULONG) left;
        }

        HRESULT STDMETHODCALLTYPE ActivateCompleted (IActivateAudioInterfaceAsyncOperation* operation) override
        {
            IUnknown* unknown = nullptr;
            HRESULT activateResult = E_FAIL;
            result = operation->GetActivateResult (&activateResult, &unknown);
            if (SUCCEEDED (result))
                result = activateResult;
            if (SUCCEEDED (result) && unknown != nullptr)
                result = unknown->QueryInterface (__uuidof (IAudioClient), reinterpret_cast<void**> (&client));
            if (unknown != nullptr)
                unknown->Release();
            SetEvent (done);
            return S_OK;
        }

    private:
        std::atomic<long> refs { 1 };
    };

    template <typename T>
    void releaseAndClear (T*& p) { if (p != nullptr) { p->Release(); p = nullptr; } }
}
#endif

//==============================================================================
class ProcessAudioCapture::Worker final : public juce::Thread
{
public:
    Worker (juce::uint32 pid, double rate)
        : juce::Thread ("ProcessAudioCapture"), processId (pid), sampleRate (rate),
          fifoSize (juce::jmax (8192, (int) (rate * 2.0))), fifo (fifoSize),
          left ((size_t) fifoSize, 0.0f), right ((size_t) fifoSize, 0.0f),
          primeSamples ((int) (rate * 0.03)), maxBuffered ((int) (rate * 0.25))
    {
    }

    ~Worker() override { stopThread (3000); }

    bool begin (juce::String& error)
    {
        startThread (juce::Thread::Priority::high);
        if (! ready.wait (3000))
        {
            error = "音の受け取りの準備が終わりませんでした"_jp;
            return false;
        }
        if (failure.isNotEmpty())
        {
            error = failure;
            return false;
        }
        return true;
    }

    int addTo (float* outLeft, float* outRight, int numSamples) noexcept
    {
        auto available = fifo.getNumReady();

        // 受け取りはかたまり (10ms くらい) で届くので、少しためてから使う (途切れないように)
        if (priming)
        {
            if (available < primeSamples)
                return 0;
            priming = false;
        }

        // ためすぎたら (時計のずれなどで)、古い分を捨てて遅れを小さくする
        if (available > maxBuffered)
        {
            fifo.finishedRead (available - primeSamples);
            available = primeSamples;
        }

        const int count = juce::jmin (numSamples, available);
        const auto scope = fifo.read (count);
        const auto add = [&] (int start, int size, int offset)
        {
            for (int i = 0; i < size; ++i)
            {
                outLeft[offset + i]  += left[(size_t) (start + i)];
                outRight[offset + i] += right[(size_t) (start + i)];
            }
        };
        add (scope.startIndex1, scope.blockSize1, 0);
        add (scope.startIndex2, scope.blockSize2, scope.blockSize1);

        if (count < numSamples)
            priming = true;   // 足りなかった: もう一度ためてから
        return count;
    }

    void run() override
    {
       #ifdef _WIN32
        CoInitializeEx (nullptr, COINIT_MULTITHREADED);
        capture();
        CoUninitialize();
       #else
        failure = "この OS では使えません"_jp;
       #endif
        ready.signal();   // 失敗したときも知らせる (成功したときは capture の中で知らせてある)
    }

private:
   #ifdef _WIN32
    void capture()
    {
        AUDIOCLIENT_ACTIVATION_PARAMS params {};
        params.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
        params.ProcessLoopbackParams.ProcessLoopbackMode = PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;
        params.ProcessLoopbackParams.TargetProcessId = (DWORD) processId;

        PROPVARIANT variant {};
        variant.vt = VT_BLOB;
        variant.blob.cbSize = sizeof (params);
        variant.blob.pBlobData = reinterpret_cast<BYTE*> (&params);

        auto* handler = new ActivationHandler();
        IActivateAudioInterfaceAsyncOperation* operation = nullptr;
        auto hr = ActivateAudioInterfaceAsync (VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof (IAudioClient),
                                               &variant, handler, &operation);
        if (SUCCEEDED (hr))
        {
            WaitForSingleObject (handler->done, 2000);
            hr = handler->result;
        }
        IAudioClient* client = handler->client;
        handler->client = nullptr;
        releaseAndClear (operation);
        handler->Release();

        if (FAILED (hr) || client == nullptr)
        {
            failure = "音の受け取りを始められませんでした (Windows 10 の 2004 より前では使えません) 0x"_jp
                      + juce::String::toHexString ((int) hr);
            releaseAndClear (client);
            return;
        }

        // 受け取る形: 32 bit float のステレオ、エンジンと同じサンプルレート (違えば Windows が変換する)
        WAVEFORMATEX format {};
        format.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
        format.nChannels = 2;
        format.nSamplesPerSec = (DWORD) juce::roundToInt (sampleRate);
        format.wBitsPerSample = 32;
        format.nBlockAlign = (WORD) (format.nChannels * format.wBitsPerSample / 8);
        format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;

        HANDLE packetEvent = CreateEventW (nullptr, FALSE, FALSE, nullptr);
        IAudioCaptureClient* captureClient = nullptr;

        hr = client->Initialize (AUDCLNT_SHAREMODE_SHARED,
                                 AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK
                                     | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                                 2000000 /* 200ms (100ns 単位) */, 0, &format, nullptr);
        if (SUCCEEDED (hr)) hr = client->SetEventHandle (packetEvent);
        if (SUCCEEDED (hr)) hr = client->GetService (__uuidof (IAudioCaptureClient), reinterpret_cast<void**> (&captureClient));
        if (SUCCEEDED (hr)) hr = client->Start();

        if (FAILED (hr))
        {
            failure = "音の受け取りの設定ができませんでした 0x"_jp + juce::String::toHexString ((int) hr);
        }
        else
        {
            ready.signal();

            while (! threadShouldExit())
            {
                WaitForSingleObject (packetEvent, 100);

                UINT32 packet = 0;
                while (SUCCEEDED (captureClient->GetNextPacketSize (&packet)) && packet > 0)
                {
                    BYTE* data = nullptr;
                    UINT32 frames = 0;
                    DWORD flags = 0;
                    if (FAILED (captureClient->GetBuffer (&data, &frames, &flags, nullptr, nullptr)))
                        break;

                    const bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 || data == nullptr;
                    push (silent ? nullptr : reinterpret_cast<const float*> (data), (int) frames);
                    captureClient->ReleaseBuffer (frames);
                }
            }
            client->Stop();
        }

        releaseAndClear (captureClient);
        releaseAndClear (client);
        CloseHandle (packetEvent);
    }
   #endif

    void push (const float* interleaved, int frames)
    {
        const auto scope = fifo.write (frames);   // 空きが足りない分は捨てる
        const auto copy = [&] (int start, int size, int offset)
        {
            for (int i = 0; i < size; ++i)
            {
                const auto frame = (size_t) (offset + i);
                left[(size_t) (start + i)]  = interleaved != nullptr ? interleaved[frame * 2]     : 0.0f;
                right[(size_t) (start + i)] = interleaved != nullptr ? interleaved[frame * 2 + 1] : 0.0f;
            }
        };
        copy (scope.startIndex1, scope.blockSize1, 0);
        copy (scope.startIndex2, scope.blockSize2, scope.blockSize1);
    }

    const juce::uint32 processId;
    const double sampleRate;
    const int fifoSize;
    juce::AbstractFifo fifo;
    std::vector<float> left, right;
    const int primeSamples, maxBuffered;
    bool priming = true;   // オーディオスレッドだけが触る
    juce::WaitableEvent ready;
    juce::String failure;
};

//==============================================================================
std::vector<juce::uint32> ProcessAudioCapture::findWebViewProcesses()
{
    std::vector<juce::uint32> result;
   #ifdef _WIN32
    const auto self = GetCurrentProcessId();
    const auto snapshot = CreateToolhelp32Snapshot (TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
        return result;

    PROCESSENTRY32W entry {};
    entry.dwSize = sizeof (entry);
    for (auto ok = Process32FirstW (snapshot, &entry); ok; ok = Process32NextW (snapshot, &entry))
        if (entry.th32ParentProcessID == self && _wcsicmp (entry.szExeFile, L"msedgewebview2.exe") == 0)
            result.push_back ((juce::uint32) entry.th32ProcessID);

    CloseHandle (snapshot);
   #endif
    return result;
}

juce::uint32 ProcessAudioCapture::currentProcessId()
{
   #ifdef _WIN32
    return (juce::uint32) GetCurrentProcessId();
   #else
    return 0;
   #endif
}

ProcessAudioCapture::ProcessAudioCapture (juce::uint32 processId, double sampleRate)
    : worker (std::make_unique<Worker> (processId, sampleRate))
{
}

ProcessAudioCapture::~ProcessAudioCapture() = default;

bool ProcessAudioCapture::start (juce::String& error)
{
    return worker->begin (error);
}

int ProcessAudioCapture::addTo (float* left, float* right, int numSamples) noexcept
{
    return worker->addTo (left, right, numSamples);
}
