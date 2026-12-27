#pragma once

#include <cstring>
#include <string>
#include <string_view>
#include <vector>
#include <juce_core/juce_core.h>

// 保存したファイル (セッション・セットリスト・記録) の JSON を、安全に読む
//
// JUCE の JSON::parse は、[ や { が入れ子になるたびに自分を呼び直す (再帰)。入れ子の深さに上限が無いので、
// 「[[[[[…」と何十万も重ねた小さなファイルで、スタック (関数の呼び出しを覚える場所) があふれ、アプリが落ちる。
// セッションの一覧は起動のたびに全部のファイルを読むので、そういうファイルを Sessions に入れられると、
// 消すまで起動できなくなる (人から受け取ったセッションで起きうる。セキュリティ.md)。
// ここでは、読む前に大きさと入れ子の深さを確かめ、超えていれば「読めなかった」(空の var) とする
namespace SafeJson
{
    // アプリが書くファイルは、プラグインの設定を入れても数 MB。それより十分大きい上限
    inline constexpr juce::int64 maxFileBytes = 64LL * 1024 * 1024;

    // アプリが書く JSON の入れ子は 10 段もない
    inline constexpr int maxDepth = 128;

    // 入れ子の深さが maxNesting 以内か (文字列の中の [ { は数えない)
    inline bool isNestingWithin (const juce::String& text, int maxNesting = maxDepth)
    {
        int depth = 0;
        bool inString = false, escaped = false;

        for (auto p = text.getCharPointer(); ! p.isEmpty(); ++p)
        {
            const auto c = *p;

            if (inString)
            {
                if (escaped)
                    escaped = false;
                else if (c == '\\')
                    escaped = true;
                else if (c == '"')
                    inString = false;
                continue;
            }

            if (c == '"')
                inString = true;
            else if (c == '[' || c == '{')
            {
                if (++depth > maxNesting)
                    return false;
            }
            else if (c == ']' || c == '}')
                --depth;
        }
        return true;
    }

    // 入れ子が深すぎるものは読まない (空の var)
    inline juce::var parse (const juce::String& text)
    {
        if (! isNestingWithin (text))
            return {};
        return juce::JSON::parse (text);
    }

    namespace detail
    {
        // 長い文字列の代わりに置く印 (前に U+001F を付ける。JSON の文字列にふつう入らない制御文字)
        inline constexpr const char* longStringMarker = "safejson-long:";

        // バイトのまま 1 回なめて、長い文字列 (maxStringBytes より長いもの) を取り出す。
        //   restore = false: 空の "" にする (一覧)
        //   restore = true : 印 (U+001F + "safejson-long:番号") にして、場所を longStrings に覚える (あとで中身を差し込む)。
        //                    \ を含む長い文字列は、そのまま残す (JSON の解析に任せる)
        // 入れ子の深さも確かめる (parse と同じ上限)。閉じていない文字列・深すぎる入れ子なら false
        struct Scan
        {
            std::string kept;
            std::vector<std::pair<size_t, size_t>> longStrings;   // 中身の始まり・長さ (バイト)
        };

        inline bool scan (const char* bytes, size_t size, size_t maxStringBytes, bool restore, Scan& out)
        {
            size_t i = 0;
            if (size >= 3 && (unsigned char) bytes[0] == 0xEF && (unsigned char) bytes[1] == 0xBB && (unsigned char) bytes[2] == 0xBF)
                i = 3;   // UTF-8 の BOM (loadFileAsString も読み飛ばす)

            out.kept.reserve (juce::jmin (size, (size_t) 256 * 1024));
            int depth = 0;

            while (i < size)
            {
                const auto c = bytes[i];
                if (c == '"')
                {
                    // 文字列の終わりの " を探す (\" は文字列の中の ")
                    auto end = i + 1;
                    bool hasEscape = false;
                    while (end < size && bytes[end] != '"')
                    {
                        if (bytes[end] == '\\')
                        {
                            hasEscape = true;
                            ++end;
                        }
                        ++end;
                    }
                    if (end >= size)
                        return false;   // 閉じていない (JSON ではない)

                    // 後ろに : が来るなら名前 (キー)。名前はそのまま残す (差し込むのは値だけ)
                    auto next = end + 1;
                    while (next < size && (bytes[next] == ' ' || bytes[next] == '\t' || bytes[next] == '\r' || bytes[next] == '\n'))
                        ++next;
                    const bool isKey = next < size && bytes[next] == ':';

                    const auto length = end - i - 1;
                    if (length <= maxStringBytes || isKey || (restore && hasEscape))
                    {
                        out.kept.append (bytes + i, end - i + 1);
                    }
                    else if (! restore)
                    {
                        out.kept += "\"\"";
                    }
                    else
                    {
                        out.kept += "\"\\u001f";
                        out.kept += longStringMarker;
                        out.kept += std::to_string (out.longStrings.size());
                        out.kept += '"';
                        out.longStrings.push_back ({ i + 1, length });
                    }
                    i = end + 1;
                    continue;
                }

                if (c == '[' || c == '{')
                {
                    if (++depth > maxDepth)
                        return false;
                }
                else if (c == ']' || c == '}')
                {
                    --depth;
                }
                out.kept += c;
                ++i;
            }
            return true;
        }

        // 印の文字列を、ファイルの中の元の中身にもどす
        inline void restoreLongStrings (juce::var& value, const char* bytes, const std::vector<std::pair<size_t, size_t>>& spans)
        {
            if (auto* object = value.getDynamicObject())
            {
                auto& properties = object->getProperties();
                for (int i = 0; i < properties.size(); ++i)
                    if (auto* child = properties.getVarPointerAt (i))
                        restoreLongStrings (*child, bytes, spans);
            }
            else if (auto* array = value.getArray())
            {
                for (auto& element : *array)
                    restoreLongStrings (element, bytes, spans);
            }
            else if (value.isString())
            {
                const auto text = value.toString();
                if (text[0] != (juce::juce_wchar) 0x1f || ! text.substring (1).startsWith (longStringMarker))
                    return;
                const auto index = text.fromFirstOccurrenceOf (longStringMarker, false, false).getIntValue();
                if (juce::isPositiveAndBelow (index, (int) spans.size()))
                {
                    const auto [start, length] = spans[(size_t) index];
                    value = juce::String::fromUTF8 (bytes + start, (int) length);
                }
            }
        }
    }

    // ファイルの中身 (バイト) を読む。大きすぎる・入れ子が深すぎる・JSON でないときは空の var。
    // 長い文字列 (プラグインの状態。Base64 で数 MB) は JSON の解析に通さず、あとで中身をそのまま差し込む。
    // JUCE の JSON::parse は 1 文字ずつ読むので、5 MB のセッションで 0.34 秒かかっていた (Debug)。結果は JSON::parse と同じ
    inline juce::var parseBytes (const void* data, size_t size)
    {
        if (size > (size_t) maxFileBytes)
            return {};

        const auto* bytes = static_cast<const char*> (data);
        // 印と同じ文字が元から入っているファイルと、UTF-16 のファイル (メモ帳で保存し直したものなど) は、ふつうに読む
        const std::string_view all (bytes, size);
        const bool utf16 = size >= 2 && (((unsigned char) bytes[0] == 0xFF && (unsigned char) bytes[1] == 0xFE)
                                         || ((unsigned char) bytes[0] == 0xFE && (unsigned char) bytes[1] == 0xFF));
        if (utf16 || all.find (detail::longStringMarker) != std::string_view::npos)
            return parse (juce::String::createStringFromData (data, (int) size));

        detail::Scan scanned;
        if (! detail::scan (bytes, size, 64 * 1024, true, scanned))
            return {};

        auto parsed = juce::JSON::parse (juce::String::fromUTF8 (scanned.kept.data(), (int) scanned.kept.size()));
        if (! scanned.longStrings.empty())
            detail::restoreLongStrings (parsed, bytes, scanned.longStrings);
        return parsed;
    }

    // ファイルを読む。無い・大きすぎる・入れ子が深すぎる・JSON でないときは空の var
    inline juce::var parseFile (const juce::File& file)
    {
        if (! file.existsAsFile() || file.getSize() > maxFileBytes)
            return {};
        juce::MemoryBlock data;
        if (! file.loadFileAsData (data))
            return {};
        return parseBytes (data.getData(), data.getSize());
    }

    // 一覧のために読む: 長い文字列 (maxStringBytes より長いもの) を空の "" にしてから読む。
    // セッションのファイルの大きさのほとんどは、プラグインの状態 (Base64 で数 MB) で、一覧には要らない。
    // 前は 42 個 (16 MB) を全部 JSON にしていて、起動のたびに 1 秒ほどかかっていた (Debug)。
    // 残り (数 KB) だけを JSON にする。開くとき (SessionStore::load) は parseBytes で全部を読む
    inline juce::var parseFileForListing (const juce::File& file, size_t maxStringBytes = 4096)
    {
        if (! file.existsAsFile() || file.getSize() > maxFileBytes)
            return {};

        juce::MemoryBlock data;
        if (! file.loadFileAsData (data))
            return {};

        const auto* bytes = static_cast<const char*> (data.getData());
        if (data.getSize() >= 2 && (((unsigned char) bytes[0] == 0xFF && (unsigned char) bytes[1] == 0xFE)
                                    || ((unsigned char) bytes[0] == 0xFE && (unsigned char) bytes[1] == 0xFF)))
            return parse (juce::String::createStringFromData (data.getData(), (int) data.getSize()));   // UTF-16 はふつうに読む

        detail::Scan scanned;
        if (! detail::scan (bytes, data.getSize(), maxStringBytes, false, scanned))
            return {};
        return juce::JSON::parse (juce::String::fromUTF8 (scanned.kept.data(), (int) scanned.kept.size()));
    }

    namespace detail
    {
        // JSON にするときに、そのまま書ける文字だけか (32〜126 の ASCII で、" と \ 以外。Base64 はこれだけでできている)
        inline bool isPlainAscii (const char* bytes, size_t length)
        {
            const auto* p = reinterpret_cast<const unsigned char*> (bytes);
            for (size_t i = 0; i < length; ++i)
            {
                const auto c = p[i];
                if ((unsigned char) (c - 32) > 94 || c == '"' || c == '\\')   // 32〜126 の外か、ダブルクォートか、バックスラッシュ
                    return false;
            }
            return true;
        }

        struct LongString
        {
            juce::String text;
            size_t bytes = 0;   // UTF-8 のバイト数 (何度も数えない)
        };

        // 長くてそのまま書ける文字列を、印 (token + 番号) に置き換えた複製を作る (元の var は変えない)
        inline juce::var replaceLongStrings (const juce::var& value, const juce::String& token, std::vector<LongString>& longStrings)
        {
            if (auto* object = value.getDynamicObject())
            {
                auto* copy = new juce::DynamicObject();
                for (const auto& property : object->getProperties())
                    copy->setProperty (property.name, replaceLongStrings (property.value, token, longStrings));
                return juce::var (copy);
            }
            if (auto* array = value.getArray())
            {
                juce::Array<juce::var> copy;
                copy.ensureStorageAllocated (array->size());
                for (const auto& element : *array)
                    copy.add (replaceLongStrings (element, token, longStrings));
                return juce::var (copy);
            }
            if (value.isString())
            {
                const auto text = value.toString();
                const auto* raw = text.toRawUTF8();
                const auto bytes = std::strlen (raw);   // getNumBytesAsUTF8 は 1 文字ずつ数えるので、C の strlen で
                if (bytes > 64 * 1024 && isPlainAscii (raw, bytes))
                {
                    longStrings.push_back ({ text, bytes });
                    return token + juce::String ((int) longStrings.size() - 1);
                }
            }
            return value;
        }
    }

    // juce::JSON::toString と同じ文字を返す (速くしたもの)。
    // JUCE は 1 文字ずつ書くので、プラグインの状態 (Base64 で数 MB) が入ったセッションで 2 秒かかっていた (5 MB、Debug)。
    // 長い文字列を印に置き換えて JSON にし、あとで印のところに元の文字列をそのまま入れる (エスケープの要らない文字だけのもの)
    inline juce::String toString (const juce::var& value, bool allOnOneLine = false)
    {
        std::vector<detail::LongString> longStrings;
        const auto token = "safejson-" + juce::Uuid().toString() + "-";   // 毎回ちがう印 (元の文字列と取り違えない)
        const auto replaced = detail::replaceLongStrings (value, token, longStrings);
        if (longStrings.empty())
            return juce::JSON::toString (value, allOnOneLine);

        const auto text = juce::JSON::toString (replaced, allOnOneLine);
        const std::string_view all (text.toRawUTF8());
        const std::string tokenUtf8 (token.toRawUTF8());

        size_t total = all.size();
        for (const auto& s : longStrings)
            total += s.bytes;
        std::string out;
        out.reserve (total);

        size_t from = 0, found = 0;
        for (auto at = all.find (tokenUtf8); at != std::string_view::npos; at = all.find (tokenUtf8, from))
        {
            auto end = at + tokenUtf8.size();
            size_t index = 0;
            bool hasDigit = false;
            while (end < all.size() && all[end] >= '0' && all[end] <= '9')
            {
                index = index * 10 + (size_t) (all[end] - '0');
                hasDigit = true;
                ++end;
            }
            // 印は "印番号" の形で、番号は 0 から順に出てくるはず。そうでなければ、ふつうに書く
            if (! hasDigit || index != found || at == 0 || all[at - 1] != '"' || end >= all.size() || all[end] != '"')
                return juce::JSON::toString (value, allOnOneLine);

            out.append (all.substr (from, at - from));
            out.append (longStrings[index].text.toRawUTF8(), longStrings[index].bytes);
            from = end;
            ++found;
        }
        if (found != longStrings.size())
            return juce::JSON::toString (value, allOnOneLine);

        out.append (all.substr (from));
        return juce::String::fromUTF8 (out.data(), (int) out.size());
    }
}
