#include "YouTubePlayer.h"
#include "WebResources.h"
#include "LockedWebBrowser.h"
#include <cstdlib>
#include "../Text.h"

namespace
{
    // https://juce.backend/ へのリクエストに、同梱のファイルを返す (ネットには出ない)
    std::optional<juce::WebBrowserComponent::Resource> provideResource (const juce::String& path)
    {
        return WebResources::findBundled (path == "/" ? juce::String ("/youtube-player.html") : path);
    }
}

YouTubePlayer::YouTubePlayer()
{
    setInterceptsMouseClicks (false, true);
}

YouTubePlayer::~YouTubePlayer() = default;

void YouTubePlayer::prepare()
{
    if (browser != nullptr)
        return;

    // アプリからの命令 (evaluateJavascript) で再生を始められるように、自動再生の制限を外す。
    // WebView2 が作られる前に、この環境変数を設定しておく必要がある
    // ウィンドウの外に置いた (park) ページを「隠れている」とみなさないよう、窓の重なりの計算も止める
    _putenv_s ("WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS",
               "--autoplay-policy=no-user-gesture-required --disable-features=CalculateNativeWinOcclusion"
               " --disable-background-media-suspend");

    const auto userData = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                              .getChildFile ("GuitarPractice").getChildFile ("WebView2");

    auto options = juce::WebBrowserComponent::Options()
                       .withBackend (juce::WebBrowserComponent::Options::Backend::webview2)
                       .withWinWebView2Options (juce::WebBrowserComponent::Options::WinWebView2()
                                                    .withUserDataFolder (userData)
                                                    .withBackgroundColour (juce::Colours::black))   // 動画のまわりと同じ真っ黒 (ページを読み込む前に見える色)
                       .withNativeIntegrationEnabled()
                       .withKeepPageLoadedWhenBrowserIsHidden()   // 隠している間もページを残す (先行準備のため)
                       .withResourceProvider (provideResource)
                       .withEventListener ("player", [this] (const juce::var& event) { handleEvent (event); });

    browser = std::make_unique<LockedWebBrowser> (options);   // 同梱のページからほかへ移れないように (LockedWebBrowser.h)
    addAndMakeVisible (*browser);
    browser->setBounds (getLocalBounds());
    browser->goToURL (juce::WebBrowserComponent::getResourceProviderRoot());
}

void YouTubePlayer::resized()
{
    if (browser != nullptr)
        browser->setBounds (getLocalBounds());
}

void YouTubePlayer::placeOver (juce::Component& target, bool fullWidth)
{
    prepare();

    if (auto* parent = getParentComponent())
    {
        auto area = parent->getLocalArea (&target, target.getLocalBounds());
        if (fullWidth)
            area = area.withX (0).withWidth (parent->getWidth());
        setBounds (area);
    }

    setVisible (true);
    toFront (false);
}

void YouTubePlayer::hide()
{
    setVisible (false);
}

void YouTubePlayer::park()
{
    prepare();
    // 遠くの左上 (ウィンドウの外) に、ふつうの大きさで置く。YouTube のプレイヤーは 200x200 より小さいと再生しないので小さくしない
    setBounds (-20000, -20000, 480, 270);
    setVisible (true);
}

//==============================================================================
void YouTubePlayer::send (const juce::var& command)
{
    if (browser == nullptr)
        return;

    browser->evaluateJavascript ("window.playerCommand && window.playerCommand(" + juce::JSON::toString (command, true) + ")");
}

namespace
{
    juce::var makeCommand (const char* type, std::initializer_list<std::pair<const char*, juce::var>> values = {})
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("type", type);
        for (const auto& [key, value] : values)
            object->setProperty (key, value);
        return juce::var (object);
    }
}

void YouTubePlayer::load (const juce::String& videoId, double startSeconds)
{
    state.videoReady = false;
    state.playerState = -1;
    state.time = startSeconds;
    state.duration = 0.0;
    send (makeCommand ("load", { { "videoId", videoId }, { "start", startSeconds } }));
}

void YouTubePlayer::showMessage (const juce::String& text)
{
    send (makeCommand ("message", { { "text", text } }));
}

void YouTubePlayer::retryApi()
{
    if (! state.apiReady)
        send (makeCommand ("retryApi"));
}

void YouTubePlayer::unload()
{
    send (makeCommand ("unload"));
    send (makeCommand ("loop", { { "a", 0.0 }, { "b", 0.0 }, { "on", false } }));
    state.videoReady = false;
    state.playerState = -1;
}

void YouTubePlayer::play()                      { send (makeCommand ("play")); }

void YouTubePlayer::setCursorHidden (bool hidden)
{
    if (hidden != std::exchange (cursorHidden, hidden))
        send (makeCommand ("cursor", { { "hidden", hidden } }));
}
void YouTubePlayer::pause()                     { send (makeCommand ("pause")); }
void YouTubePlayer::seek (double seconds)
{
    state.time = seconds;   // 次の報告が届くまでの間も、表示が新しい位置になるように
    state.receivedAtMs = juce::Time::getMillisecondCounterHiRes();
    send (makeCommand ("seek", { { "seconds", seconds } }));
}
void YouTubePlayer::setRate (double rate)       { send (makeCommand ("rate", { { "rate", rate } })); }
void YouTubePlayer::setVolume (double gain)     { send (makeCommand ("volume", { { "volume", juce::jlimit (0, 100, juce::roundToInt (gain * 100.0)) } })); }

void YouTubePlayer::setLoop (double startSeconds, double endSeconds, bool enabled)
{
    send (makeCommand ("loop", { { "a", startSeconds }, { "b", endSeconds }, { "on", enabled } }));
}

void YouTubePlayer::warmUp()
{
    send (makeCommand ("warmUp"));
}

void YouTubePlayer::showCountdown (int number, const juce::String& caption)
{
    send (makeCommand ("countdown", { { "number", number }, { "caption", caption } }));
}

void YouTubePlayer::setPanelButtonShown (bool shown)
{
    if (shown != std::exchange (panelButtonShown, shown))
        send (makeCommand ("panelButton", { { "shown", shown } }));
}

void YouTubePlayer::setCorners (float radius, juce::Colour outside, juce::Colour border)
{
    const Corners next { radius, outside, border };
    if (next == corners)
        return;   // 画面を並べ直すたびに呼ばれるので、変わったときだけ送る
    corners = next;
    sendCorners();
}

void YouTubePlayer::sendCorners()
{
    send (makeCommand ("corners", { { "radius", corners.radius },
                                    { "outside", "#" + corners.outside.toDisplayString (false) },
                                    { "border", "#" + corners.border.toDisplayString (false) } }));
}

void YouTubePlayer::setBackground (juce::Colour colour, juce::Colour text)
{
    background = std::make_pair (colour, text);
    // ページがまだ読み込まれていなければ届かないが、読み込み終わり (pageReady) でもう一度送る
    send (makeCommand ("background", { { "colour", "#" + colour.toDisplayString (false) },
                                       { "text", "#" + text.toDisplayString (false) } }));
}

double YouTubePlayer::getEstimatedTime() const
{
    if (! isPlaying())
        return state.time;

    const auto elapsed = (juce::Time::getMillisecondCounterHiRes() - state.receivedAtMs) / 1000.0;
    return state.time + juce::jlimit (0.0, 0.5, elapsed) * state.rate;
}

//==============================================================================
void YouTubePlayer::handleEvent (const juce::var& event)
{
    const auto type = event["type"].toString();

    if (type == "pageReady")
    {
        state.pageReady = true;
        if (background.has_value())
            setBackground (background->first, background->second);
        if (panelButtonShown)
            send (makeCommand ("panelButton", { { "shown", true } }));
        if (corners.radius > 0.0f)
            sendCorners();
        return;
    }

    if (type == "apiReady")
    {
        state.apiReady = true;
        if (onApiReady != nullptr)
            onApiReady();
        return;
    }

    if (type == "key")
    {
        if (onKey != nullptr)
            onKey (event["key"].toString());
        return;
    }

    if (type == "showPanel")
    {
        if (onShowPanel != nullptr)
            onShowPanel();
        return;
    }

    if (type == "clicked")
    {
        if (onClicked != nullptr)
            onClicked();
        return;
    }

    if (type == "error")
    {
        const auto code = event["code"];
        if (isVideoUnavailable (code) && onVideoUnavailable != nullptr)
            onVideoUnavailable (describeError (code));
        else if (onError != nullptr)
            onError (describeError (code));
        return;
    }

    if (type == "ready" || type == "state" || type == "tick")
    {
        if (event.hasProperty ("state"))
        {
            state.playerState = (int) event["state"];
            state.time = (double) event["time"];
            state.duration = (double) event["duration"];
            state.rate = (double) event["rate"];
            state.receivedAtMs = juce::Time::getMillisecondCounterHiRes();
        }

        // 長さが分かれば、操作できる状態
        if (type == "ready" || state.duration > 0.0)
            state.videoReady = true;

        if (onStateChanged != nullptr)
            onStateChanged();
    }
}

bool YouTubePlayer::isVideoUnavailable (const juce::var& code)
{
    // 100: 動画が見つからない (削除された・非公開)。"offline" (つながらない) などの文字の値は違う
    return ! code.isString() && (int) code == 100;
}

juce::String YouTubePlayer::describeError (const juce::var& code)
{
    if (code.toString() == "offline")
        return "YouTube に接続できません。インターネット接続を確認してください"_jp;

    switch ((int) code)
    {
        case 2:   return "動画の URL が正しくありません"_jp;
        case 5:   return "この動画は再生できません (プレイヤーのエラー)"_jp;
        case 100: return "動画が見つかりません (削除されたか、非公開です)"_jp;
        case 101:
        case 150: return "この動画は、ほかのアプリでの再生が許可されていません。YouTube のサイトで再生してください"_jp;
        case 153: return "YouTube が埋め込み先を確認できず、再生を拒否しました (エラー 153)"_jp;
        default:  return "YouTube のエラー ("_jp + code.toString() + ")";
    }
}
