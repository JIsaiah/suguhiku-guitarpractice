#pragma once

#include <juce_core/juce_core.h>
#include "../Model/Session.h"

// フリー演奏 (一覧の「フリー演奏」のタブ) の音色・プリセット・ミキサー・メトロノームの設定 (作者の指示 2026-12-27)。
// 一覧に出るセッションとは別に、アプリの設定と同じフォルダ (%APPDATA%\GuitarPractice) の free-play.json に入れる。
// 変えたらすぐ保存する (保存のボタンは無い)
namespace FreePlayStore
{
    // 試すとき (テスト・開発用の画面写し) だけ、ほかの場所に向ける。空なら本当の場所
    inline juce::File& fileOverride()
    {
        static juce::File f;
        return f;
    }

    inline juce::File file()
    {
        if (fileOverride() != juce::File())
            return fileOverride();
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                   .getChildFile ("GuitarPractice").getChildFile ("free-play.json");
    }

    // 無い・読めないときは、新しいフリー演奏 (クリーン・メトロノームは 120)
    inline Session load()
    {
        constexpr juce::int64 maxBytes = 64 * 1024 * 1024;   // VST の状態が入るので大きめ。それより大きいものは読まない
        const auto f = file();
        if (f.existsAsFile() && f.getSize() <= maxBytes)
        {
            const auto parsed = juce::JSON::parse (f.loadFileAsString());
            if (parsed.isObject())
                return Session::fromVar (parsed);
        }

        Session session;
        session.title = juce::String::fromUTF8 ("フリー演奏");
        session.bpm = 120.0;
        return session;
    }

    inline bool save (const Session& session)
    {
        const auto f = file();
        return f.getParentDirectory().createDirectory().wasOk()
            && f.replaceWithText (juce::JSON::toString (session.toVar()));
    }
}
