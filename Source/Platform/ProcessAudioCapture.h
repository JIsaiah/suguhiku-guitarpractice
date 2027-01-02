#pragma once

#include <juce_core/juce_core.h>
#include <atomic>
#include <memory>
#include <vector>

// ほかのプロセス (とその子のプロセス) が鳴らしている音を、横から受け取る (Windows の「プロセスのループバック」。
// Windows 10 の 2004 以降)。録音に YouTube の音を入れるために使う (作者の指摘 2027-01-02)。
// YouTube とタブ譜の音は WebView2 (msedgewebview2.exe。このアプリが起動した子のプロセス) が直接鳴らしていて、
// AudioEngine を通らないため。
//
//  - 受け取るのは別のスレッド。受け取った音はロックフリーの FIFO にためる
//  - オーディオスレッドは addTo で、たまった分を足す (待たない・メモリを確保しない)
class ProcessAudioCapture final
{
public:
    // このアプリの子のプロセスのうち、WebView2 (msedgewebview2.exe) のもの
    static std::vector<juce::uint32> findWebViewProcesses();
    static juce::uint32 currentProcessId();   // 確認用 (--metronome-check)

    ProcessAudioCapture (juce::uint32 processId, double sampleRate);
    ~ProcessAudioCapture();

    // 受け取りを始める (準備ができるまで、最大 3 秒待つ)。できなければ false と error
    bool start (juce::String& error);

    // オーディオスレッドから: たまった音を left・right に足す。足したサンプル数を返す
    int addTo (float* left, float* right, int numSamples) noexcept;

private:
    class Worker;
    std::unique_ptr<Worker> worker;
};
