#pragma once

#include <cstddef>
#include <juce_core/juce_core.h>

// SHA-256 のハッシュ (16 進の小文字 64 文字。juce::SHA256::toHexString と同じ形)。
// セッションのファイル (プラグインの状態で数 MB) が「この PC のものか」を確かめるのに使う (SessionTrust.h)。
// JUCE の SHA256 は 1 バイトずつ計算するので、5 MB に 0.24 秒かかっていた (Debug)。
// Windows では、Windows の暗号の機能 (BCrypt。CPU の SHA 命令を使う) で計算する。使えないときは JUCE の SHA256。
// windows.h を読むと JUCE の名前と衝突することがあるので、別のファイル (FastHash.cpp) にしている
namespace FastHash
{
    juce::String sha256Hex (const void* data, size_t size);
}
