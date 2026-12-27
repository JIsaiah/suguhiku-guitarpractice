#include <juce_core/juce_core.h>
#include "../Source/Model/SafeJson.h"
#include "../Source/Model/SessionStore.h"
#include "../Source/Library/FreePlayStore.h"
#include "../Source/Platform/FastHash.h"
#include <juce_cryptography/juce_cryptography.h>

// 速く読む仕組みのテスト (2026-12-27):
//   SafeJson::parseBytes          長い文字列 (プラグインの状態) を JSON の解析に通さず、あとで差し込む。結果は JSON::parse と同じか
//   SafeJson::parseFileForListing 一覧のために、長い文字列を "" にして読む
//   SessionStore::load            1 回読んだバイトのハッシュで、この PC のものかを確かめる (読み直さない)
class FastJsonTests final : public juce::UnitTest
{
public:
    FastJsonTests() : juce::UnitTest ("Fast JSON reading", "Model") {}

    void runTest() override
    {
        const auto root = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getChildFile ("gp-fastjson-" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt()));
        root.createDirectory();

        testHashSameAsJuce();
        testSameAsJuceParse();
        testWriterSameAsJuce();
        testBrokenInput();
        testListing (root.getChildFile ("listing"));
        testStoreLoadAndTrust (root.getChildFile ("store"));
        testFreePlayStore (root.getChildFile ("free"));
        testPluginStateLayout();

        root.deleteRecursively();
    }

private:
    // 長い Base64 の文字列 (プラグインの状態に似たもの)
    static juce::String base64Of (int bytes)
    {
        juce::MemoryBlock data ((size_t) bytes);
        juce::Random random (42);
        random.fillBitsRandomly (data.getData(), data.getSize());
        return data.toBase64Encoding();
    }

    // 縮みやすい状態 (本物の VST の状態のように、同じ並びがくり返すもの)
    static juce::String compressibleBase64Of (int bytes)
    {
        juce::MemoryBlock data ((size_t) bytes);
        auto* p = static_cast<juce::uint8*> (data.getData());
        juce::Random random (7);
        for (int i = 0; i < bytes; ++i)
            p[i] = (juce::uint8) ((i % 97) < 90 ? (i % 13) : random.nextInt (256));
        return data.toBase64Encoding();
    }

    static juce::var parseFast (const juce::String& text)
    {
        const auto utf8 = text.toUTF8();
        return SafeJson::parseBytes (utf8.getAddress(), utf8.sizeInBytes() - 1);
    }

    void expectSameAsJuce (const juce::String& text, const juce::String& what)
    {
        const auto expected = juce::JSON::parse (text);
        const auto actual = parseFast (text);
        expectEquals (juce::JSON::toString (actual, true), juce::JSON::toString (expected, true), what);
    }

    void testSameAsJuceParse()
    {
        beginTest ("parseBytes gives the same result as JSON::parse");
        {
            const auto state = base64Of (300 * 1024);   // 400 KB の文字列
            const auto longJapanese = juce::String::repeatedString (juce::String::fromUTF8 ("日本語のテキスト"), 10000);
            const auto longEscaped = juce::String::repeatedString ("a\\\"b\\\\c\\n\\u00e9", 10000);
            const auto longKey = juce::String::repeatedString ("k", 70000);

            expectSameAsJuce ("{\"title\": \"abc\", \"n\": 1.5, \"b\": true, \"z\": null}", "small object");
            expectSameAsJuce ("{\"plugin_state\": \"" + state + "\", \"title\": \"x\"}", "long Base64 value");
            expectSameAsJuce ("{\"a\": [\"" + state + "\", \"short\", \"" + state + "\"]}", "long strings in an array");
            expectSameAsJuce ("{\"tone_slots\": [{\"plugin_state\": \"" + state + "\"}, {\"plugin_state\": \"\"}]}", "nested long value");
            expectSameAsJuce ("{\"jp\": \"" + longJapanese + "\"}", "long UTF-8 value");
            expectSameAsJuce ("{\"esc\": \"" + longEscaped + "\"}", "long value with escapes (left to JSON::parse)");
            expectSameAsJuce ("{\"" + longKey + "\": 1}", "long key stays a key");
            expectSameAsJuce ("{\"" + longKey + "\"  :  \"" + state + "\"}", "long key with spaces before the colon");
            expectSameAsJuce ("\"" + state + "\"", "a bare long string");
            expectSameAsJuce ("[1, 2, 3]", "array");

            // 印と同じ文字がもともと入っていても、取り違えない
            const auto withMarker = "{\"a\": \"safejson-long:0\", \"b\": \"" + state + "\"}";
            expectSameAsJuce (withMarker, "text that already contains the marker");
            const auto withControlMarker = "{\"a\": \"\\u001fsafejson-long:0\", \"b\": \"" + state + "\"}";
            expectSameAsJuce (withControlMarker, "text that contains the marker with U+001F");

            // UTF-8 の BOM
            const auto withBom = juce::String::fromUTF8 ("\xef\xbb\xbf") + "{\"title\": \"bom\", \"s\": \"" + state + "\"}";
            const auto utf8 = withBom.toUTF8();
            const auto parsed = SafeJson::parseBytes (utf8.getAddress(), utf8.sizeInBytes() - 1);
            expectEquals (parsed["title"].toString(), juce::String ("bom"));
            expectEquals (parsed["s"].toString(), state);
        }
    }

    void testHashSameAsJuce()
    {
        // 前の版が known-sessions.json に書いたハッシュ (JUCE の SHA256) と同じでないと、作者のセッションが
        // 「人から受け取ったもの」になってしまう
        beginTest ("FastHash::sha256Hex gives the same text as juce::SHA256");
        {
            juce::Random random (7);
            for (const auto size : { 0, 1, 55, 56, 63, 64, 65, 1000, 1024 * 1024 + 13 })
            {
                juce::MemoryBlock data ((size_t) size);
                if (size > 0)
                    random.fillBitsRandomly (data.getData(), data.getSize());
                expectEquals (FastHash::sha256Hex (data.getData(), data.getSize()),
                              juce::SHA256 (data.getData(), data.getSize()).toHexString(), "size " + juce::String (size));
            }
            // よく知られた値: "abc"
            expectEquals (FastHash::sha256Hex ("abc", 3),
                          juce::String ("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
        }
    }

    void expectSameText (const juce::var& value, const juce::String& what)
    {
        expectEquals (SafeJson::toString (value), juce::JSON::toString (value), what);
        expectEquals (SafeJson::toString (value, true), juce::JSON::toString (value, true), what + " (one line)");
    }

    void testWriterSameAsJuce()
    {
        beginTest ("SafeJson::toString writes exactly the same text as JSON::toString");
        {
            const auto state = base64Of (300 * 1024);
            const auto other = base64Of (80 * 1024);
            const auto longJapanese = juce::String::repeatedString (juce::String::fromUTF8 ("日本語"), 30000);
            const auto longQuoted = juce::String::repeatedString ("a\"b\\c\n", 20000);

            expectSameText (juce::JSON::parse ("{\"title\": \"abc\", \"n\": 1.5, \"a\": [1, 2, {\"b\": null}]}"), "small object (no long strings)");

            auto* object = new juce::DynamicObject();
            object->setProperty ("title", juce::String::fromUTF8 ("曲名 \"quoted\""));
            object->setProperty ("plugin_state", state);
            object->setProperty ("jp", longJapanese);         // 長いが ASCII でない: JUCE に任せる
            object->setProperty ("quoted", longQuoted);       // 長いが " や \ がある: JUCE に任せる
            object->setProperty ("short", "x");
            juce::Array<juce::var> slots;
            auto* slot = new juce::DynamicObject();
            slot->setProperty ("plugin_state", other);
            slots.add (juce::var (slot));
            slots.add (juce::var());
            slots.add (state);
            object->setProperty ("tone_slots", slots);
            object->setProperty ("looks_like_marker", "safejson-12345-0");   // 印に似た文字列
            const juce::var value (object);

            expectSameText (value, "object with long Base64, long non-ASCII and long escaped strings");
            expectSameText (juce::var (state), "a bare long string");

            // 書いたものを読むと、元と同じ
            const auto back = SafeJson::parseBytes (SafeJson::toString (value).toRawUTF8(), SafeJson::toString (value).getNumBytesAsUTF8());
            expectEquals (juce::JSON::toString (back), juce::JSON::toString (value), "round trip");

            // 元の var は変わらない (印に置き換えるのは複製)
            expect (value["plugin_state"].toString() == state);
            expect (value["tone_slots"][0]["plugin_state"].toString() == other);
        }
    }

    void testBrokenInput()
    {
        beginTest ("parseBytes rejects broken and deeply nested input without crashing");
        {
            const auto nested = [] (int depth) { return juce::String::repeatedString ("[", depth) + juce::String::repeatedString ("]", depth); };
            expect (parseFast (nested (200000)).isVoid());
            expect (parseFast ("{\"a\": \"unterminated").isVoid());
            expect (parseFast ("{\"a\": \"ends with backslash\\").isVoid());
            expect (parseFast ("").isVoid());
            expect (parseFast ("{\"a\": \"" + base64Of (100 * 1024)).isVoid());   // 長い文字列のまま切れている
            expect (parseFast (nested (SafeJson::maxDepth)).isArray());
            expect (parseFast (nested (SafeJson::maxDepth + 1)).isVoid());

            const char binary[] = { '\xff', '\xfe', '\x00', '\x00', '\x80', '\x81' };
            juce::ignoreUnused (SafeJson::parseBytes (binary, sizeof (binary)));   // 落ちなければよい
        }
    }

    void testListing (const juce::File& dir)
    {
        beginTest ("Listing reads short fields and drops long strings");
        {
            dir.createDirectory();
            const auto file = dir.getChildFile ("s.json");
            const auto state = base64Of (200 * 1024);
            file.replaceWithText ("{\"title\": \"" + juce::String::fromUTF8 ("曲名") + "\", \"tempo\": {\"bpm\": 140},"
                                  " \"plugin_state\": \"" + state + "\", \"short\": \"keep\"}");
            const auto listed = SafeJson::parseFileForListing (file);
            expectEquals (listed["title"].toString(), juce::String::fromUTF8 ("曲名"));
            expectEquals ((double) listed["tempo"]["bpm"], 140.0);
            expectEquals (listed["plugin_state"].toString(), juce::String());
            expectEquals (listed["short"].toString(), juce::String ("keep"));

            const auto full = SafeJson::parseFile (file);
            expectEquals (full["plugin_state"].toString(), state);

            // UTF-16 で保存し直したファイル (メモ帳など) も読める
            const auto utf16File = dir.getChildFile ("utf16.json");
            utf16File.replaceWithText ("{\"title\": \"wide\"}", true, true);
            expectEquals (SafeJson::parseFileForListing (utf16File)["title"].toString(), juce::String ("wide"));
            expectEquals (SafeJson::parseFile (utf16File)["title"].toString(), juce::String ("wide"));
        }
    }

    void testStoreLoadAndTrust (const juce::File& dir)
    {
        beginTest ("A session with a large plugin state lists, loads exactly, and stays trusted");
        {
            SessionStore store (dir.getChildFile ("Sessions"), dir.getChildFile ("known.json"));
            Session s;
            s.title = "Big";
            s.pluginPath = "C:\\Program Files\\Common Files\\VST3\\X.vst3";
            s.pluginState = base64Of (2 * 1024 * 1024);   // 2.7 MB
            s.toneSlots[1].tonePresetId = "tone3000";   // 空のプリセットは保存されないので、VST のプリセットにする
            s.toneSlots[1].pluginPath = s.pluginPath;
            s.toneSlots[1].pluginState = base64Of (500 * 1024);
            expect (store.save (s));

            const auto entries = store.list();
            expectEquals ((int) entries.size(), 1);
            expectEquals (entries[0].title, juce::String ("Big"));

            const auto loaded = store.load (s.id);
            expect (loaded.has_value());
            if (loaded.has_value())
            {
                expect (loaded->pluginState == s.pluginState, "plugin state is restored exactly");
                expect (loaded->toneSlots[1].pluginState == s.toneSlots[1].pluginState, "slot plugin state is restored exactly");
            }
            expect (store.isFromThisPc (s.id), "saved here, loaded once: trusted");

            // アプリの外で書き換えた (中身が違う) ファイルは、読み直すと信じない
            const auto file = store.getDirectory().getChildFile (s.id + SessionStore::fileExtension);
            auto text = file.loadFileAsString();
            text = text.replaceFirstOccurrenceOf ("\"Big\"", "\"Bog\"");
            juce::Thread::sleep (20);
            expect (file.replaceWithText (text));
            expect (! store.isFromThisPc (s.id), "changed outside the app: not trusted (time and size checked)");
            expect (store.load (s.id).has_value());
            expect (! store.isFromThisPc (s.id), "changed outside the app, loaded again: not trusted");

            // 「信頼して開く」と、次からは信じる
            store.trustSession (s.id);
            expect (store.isFromThisPc (s.id));
            expect (store.load (s.id).has_value());
            expect (store.isFromThisPc (s.id));

            // 星をつけるなど、アプリが書き直したあとも信じたまま (書き直す前に信じていたので)
            // (曲名を外で "Bog" に変えたので、書き直すとファイル名も変わる。新しい id で確かめる)
            const auto updated = store.update (s.id, [] (Session& x) { x.difficulty = 3; });
            expect (updated.has_value());
            if (updated.has_value())
            {
                expect (store.isFromThisPc (updated->id));
                expect (store.load (updated->id).has_value());
                expect (store.isFromThisPc (updated->id));
            }
        }
    }

    // VST の状態の保存の形 (版 4): 最後の plugin_states にまとめる・今の音色とプリセットが同じなら 1 回だけ・縮める
    void testPluginStateLayout()
    {
        beginTest ("Plugin states go last, compressed, and the current tone refers to an equal preset");
        {
            Session s;
            s.title = "Layout";
            s.pluginPath = "C:\\X.vst3";
            s.pluginState = compressibleBase64Of (600 * 1024);
            s.toneSlots[0].tonePresetId = "tone3000";
            s.toneSlots[0].pluginPath = s.pluginPath;
            s.toneSlots[0].pluginState = s.pluginState;   // 今の音色 = プリセット 1
            s.toneSlots[2].tonePresetId = "tone3000";
            s.toneSlots[2].pluginPath = s.pluginPath;
            s.toneSlots[2].pluginState = base64Of (8 * 1024);   // 縮まないもの: そのまま書く

            const auto text = SafeJson::toString (s.toVar());
            expect (text.lastIndexOf ("\"plugin_states\"") > text.lastIndexOf ("\"tone\""), "plugin_states comes after the other fields");
            expect (! text.contains ("\"plugin_state\""), "no state inside the presets");
            expect (text.contains ("\"state_from_preset\": 1"), "current tone refers to preset 1");
            expect (! text.contains ("\"current\""), "the same state is not written twice");
            expect (text.contains ("\"zlib:"), "large states are compressed");
            expect (text.length() < s.pluginState.length() / 4, "file is much smaller");

            const auto back = Session::fromVar (parseFast (text));
            expect (back.pluginState == s.pluginState, "current state restored exactly");
            expect (back.toneSlots[0].pluginState == s.toneSlots[0].pluginState, "preset 1 restored exactly");
            expect (back.toneSlots[2].pluginState == s.toneSlots[2].pluginState, "uncompressible preset 3 restored exactly");
            expect (back.toneSlots[1].pluginState.isEmpty());

            // 今の音色を変えたら、別に書く
            auto changed = s;
            changed.pluginState = compressibleBase64Of (300 * 1024);
            const auto text2 = SafeJson::toString (changed.toVar());
            expect (text2.contains ("\"current\"") && ! text2.contains ("state_from_preset"));
            expect (Session::fromVar (parseFast (text2)).pluginState == changed.pluginState);

            // 同じ状態でも VST が違えば、参照にしない
            auto otherPlugin = s;
            otherPlugin.pluginPath = "C:\\Y.vst3";
            expect (! SafeJson::toString (otherPlugin.toVar()).contains ("state_from_preset"));

            // 2 回目の保存は前と同じ文字になる (覚えておいた結果を使う)
            expectEquals (SafeJson::toString (s.toVar()), text);
        }

        beginTest ("Old session files (state inside presets and tone) still load");
        {
            const auto state = compressibleBase64Of (4000);
            auto* slot = new juce::DynamicObject();
            slot->setProperty ("preset_id", "tone3000");
            slot->setProperty ("plugin_path", "C:\\X.vst3");
            slot->setProperty ("plugin_state", state);
            auto* plugin = new juce::DynamicObject();
            plugin->setProperty ("path", "C:\\X.vst3");
            plugin->setProperty ("state", "abc");
            auto* tone = new juce::DynamicObject();
            tone->setProperty ("vst3", juce::Array<juce::var> { juce::var (plugin) });
            auto* root = new juce::DynamicObject();
            root->setProperty ("version", 3);
            root->setProperty ("tone_slots", juce::Array<juce::var> { juce::var (slot) });
            root->setProperty ("tone", juce::var (tone));

            const auto back = Session::fromVar (juce::var (root));
            expect (back.toneSlots[0].pluginState == state);
            expectEquals (back.pluginState, juce::String ("abc"));
            expectEquals (back.pluginPath, juce::String ("C:\\X.vst3"));
        }

        beginTest ("Broken compressed states give an empty state, not a crash or a huge allocation");
        {
            const auto good = PluginStateCodec::compress (compressibleBase64Of (50 * 1024));
            expect (good.startsWith ("zlib:"));
            expect (PluginStateCodec::decompress (good) == compressibleBase64Of (50 * 1024));

            const auto body = good.fromLastOccurrenceOf (":", false, false);
            const juce::String broken[] = {
                "zlib:", "zlib::", "zlib:abc:xyz", "zlib:-5:" + body, "zlib:0:" + body,
                "zlib:99999999999:" + body,               // 上限より大きい
                "zlib:51200:" + body.substring (0, body.length() / 2),   // 途中で切れた
                "zlib:51201:" + body,                     // 大きさが合わない
                "zlib:51200:!!!!not base64!!!!",
                "zlib:51200:" + juce::Base64::toBase64 ("not zlib at all", 15),
            };
            for (const auto& b : broken)
                expect (PluginStateCodec::decompress (b).isEmpty(), b.substring (0, 30));

            // 小さく書いてあっても、本当は大きく広がるもの (zip bomb): 書いてある大きさまでしか広げない
            juce::MemoryOutputStream packed;
            {
                juce::GZIPCompressorOutputStream zip (packed, 9);
                juce::HeapBlock<char> zeros (1024 * 1024, true);
                for (int i = 0; i < 64; ++i)
                    zip.write (zeros, 1024 * 1024);   // 64 MB の 0
            }
            const auto bomb = "zlib:1000:" + juce::Base64::toBase64 (packed.getData(), packed.getDataSize());
            expect (PluginStateCodec::decompress (bomb).isEmpty(), "more data than declared: rejected");

            // 速く書いた JUCE の形が、JUCE (MemoryBlock::toBase64Encoding) と同じ文字か: 端数 (3 で割った余り) がどれでも
            for (const int size : { 3000, 3001, 3002, 3003, 65536, 65537, 200001 })
            {
                const auto state = compressibleBase64Of (size);
                const auto packedState = PluginStateCodec::compress (state);
                expect (packedState.startsWith ("zlib:"), juce::String (size));
                PluginStateCodec::forgetRemembered();   // 覚えた結果でなく、本当に広げる
                expect (PluginStateCodec::decompress (packedState) == state, "same as JUCE: " + juce::String (size));
            }
            // 縮まないもの (でたらめなバイト) は、そのまま書く
            const auto randomState = base64Of (8000);
            expectEquals (PluginStateCodec::compress (randomState), randomState);

            // JUCE が書いた形と 1 文字でも違うもの (使わないビットが 0 でない・大きさの頭に 0・文字の数が違う) は縮めない
            {
                const auto state = compressibleBase64Of (3001);   // 端数 1 バイト = 最後の 2 文字の 2 文字目は 2 ビットだけ使う
                auto lastNonZeroBits = state.dropLastCharacters (1) + "+";
                expectEquals (PluginStateCodec::compress (lastNonZeroBits), lastNonZeroBits);
                const auto leadingZero = "0" + state;
                expectEquals (PluginStateCodec::compress (leadingZero), leadingZero);
                const auto extraChar = state + "A";
                expectEquals (PluginStateCodec::compress (extraChar), extraChar);
                const auto withSpace = state.substring (0, 100) + " " + state.substring (100);
                expectEquals (PluginStateCodec::compress (withSpace), withSpace);
            }

            // 縮めないもの: 短い・JUCE の形でない (広げて同じに戻らない)
            expectEquals (PluginStateCodec::compress ("12.abc"), juce::String ("12.abc"));
            const auto notJuce = juce::String::repeatedString ("hello world ", 500);
            expectEquals (PluginStateCodec::compress (notJuce), notJuce);
            expectEquals (PluginStateCodec::decompress (notJuce), notJuce);
        }
    }

    void testFreePlayStore (const juce::File& dir)
    {
        beginTest ("A broken or deeply nested free-play.json gives a fresh free-play session");
        {
            dir.createDirectory();
            const auto file = dir.getChildFile ("free-play.json");
            FreePlayStore::fileOverride() = file;

            file.replaceWithText (juce::String::repeatedString ("[", 200000));
            expectEquals (FreePlayStore::load().bpm, 120.0);
            file.replaceWithText ("[1, 2]");
            expectEquals (FreePlayStore::load().bpm, 120.0);

            Session s = FreePlayStore::load();
            s.bpm = 97.0;
            s.pluginPath = "C:\\X.vst3";   // VST の状態は、VST のパスと一緒に保存される
            s.pluginState = base64Of (300 * 1024);
            expect (FreePlayStore::save (s));
            const auto back = FreePlayStore::load();
            expectEquals (back.bpm, 97.0);
            expect (back.pluginState == s.pluginState);

            FreePlayStore::fileOverride() = juce::File();
        }
    }
};

static FastJsonTests fastJsonTests;
