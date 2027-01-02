#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

// 録音を書き出す (作者の指示 2027-01-02: 録音の保存の画面で .wav か .mp3 を選ぶ)
namespace AudioExport
{
    // Windows の「ダウンロード」のフォルダー (見つからなければ、ホームの下の Downloads)
    juce::File downloadsFolder();

    // buffer の [start, start + length) を書く。失敗したら false と error
    bool writeWav (const juce::AudioBuffer<float>& buffer, int start, int length, double sampleRate,
                   const juce::File& file, juce::String& error);

    // MP3 は Windows に入っている MP3 のエンコーダー (Media Foundation。Windows 8 以降) で書く。
    // MP3 は 32000・44100・48000 Hz だけなので、ほかのサンプルレートなら 48000 Hz に変換してから書く
    bool writeMp3 (const juce::AudioBuffer<float>& buffer, int start, int length, double sampleRate,
                   const juce::File& file, juce::String& error);
}
