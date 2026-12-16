#pragma once

// 起動したウィンドウを前に出し、キー入力を受け取る (Windows のみ。作者の指示: 起動してすぐ Enter で一番上の曲を開けるように)
// Windows は、ほかのアプリ (Zed などのエディタ・ターミナル) から起動されたアプリが、勝手に前に出るのを止める
// (SetForegroundWindow が効かず、タスクバーが光るだけになる)。今前にあるウィンドウの入力に一時的につないでから前に出す。
// 起動したときに1回だけ使う。windows.h を読むと JUCE の名前と衝突することがあるので、別のファイルにしている
namespace Foreground
{
    // window は juce::Component::getWindowHandle() の値 (nullptr なら何もしない)
    void bringToFront (void* window);
}
