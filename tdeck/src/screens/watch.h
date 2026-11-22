#pragma once
#include "core/app.h"
#include "ui/feedlist.h"
#include "ui/sheet.h"
#include "net/models.h"
#include "player/player.h"
#include "screens/common.h"
#include <memory>
#include <string>
#include <vector>

// Watch screen: the player (video) and the info page (one scrolling page).
//
// Player mode:  Enter/Click/Space play-pause (a pause saves the position), Left/Right seek 10 s,
//               Up/Down volume in 1 % steps (5 % after ten repeats), m menu, n next video,
//               i info page, Backspace/ESC leave (stops the player, pops one screen).
// Menu (m):     over the picture, the video keeps playing. Up/Down move, Enter chooses, Backspace/ESC
//               goes back (at the top it closes), m closes. Items: captions (off, the tracks, a
//               translation into Japanese), picture rate (fps: reopens at the current position),
//               audio only (toggle, reopens at the current position), watch later, open channel,
//               share (shows the link), close.
// Info page:    Up/Down move the focus (the page scrolls to keep it visible),
//               Left/Right switch inside the channel row (channel | subscribe) and the
//               action row (like | watch later | download | share | captions), Enter activates,
//               c comments, i or Backspace/ESC back to the player.
//               m (or Sym+Enter) on a related video opens its video menu.
//
// History: written only at the save points: a pause, leaving the screen, another video taking the
// stream, the end of the video. While the video plays, the position stays in RAM (lastPos).
//
// The player keeps running while the info page or another screen is shown. Only
// the picture is switched off (Player::setVideoVisible) and the App draws the screen.
class WatchScreen : public Screen {
public:
    const char* name() const override { return "WatchScreen"; }
    WatchScreen(const std::string& videoId, const std::string& list = "");
    ~WatchScreen() override;
    void onEnter() override;
    void onLeave() override;
    void onPause() override;
    void onResume() override;
    void onEvent(const InputEvent&) override;
    void tick() override;
    void draw(lgfx::LGFX_Sprite& canvas, bool full) override;
private:
    enum RowKind { R_CHANNEL, R_ACTIONS, R_DESC, R_COMMENTS, R_REL, R_MORE, R_RETRY };
    struct Row { RowKind kind; int idx; int y; int h; };
    enum class MenuLevel { Main, Captions, Quality, Share };
    struct MenuRow { int act = 0; int arg = 0; };   // what a menu row does (see watch.cpp)

    std::string videoId;
    std::string listId;
    pt::net::WatchInfo info{};
    pt::net::PlayInfo playInfo{};   // the play response: session id, duration, caption tracks
    bool playStarted = false;
    bool isLive = false;       // live stream (PlayInfo.isLive): the mini bar shows LIVE
    bool playerMode = true;    // true = player, false = info page
    bool covered = false;      // another screen is on top of this one
    // Playback (the picture) and the info page load separately: the stream starts as soon
    // as its request answers, whatever the info request does. loading/error belong to
    // playback; infoLoading/infoError to the info page (its error row has a retry).
    bool loading = false;
    bool error = false;
    std::string errorMsg;
    bool botcheck = false;
    bool infoLoading = false;
    bool infoError = false;
    std::string infoErrorMsg;
    std::string playTitle;     // from the play response: shown until the info arrives
    // Related list: the model and the thumbnail cache of FeedList (rows are drawn here).
    ui::FeedList related;
    bool autoplayPending = false;
    int countdown = 0;
    uint32_t countdownUntil = 0;
    std::string nextVideoId;
    float lastPos = 0;         // the resume position kept in RAM while the video plays
    uint32_t lastInfoRedraw = 0;
    uint32_t watchReqId = 0, playReqId = 0, relReqId = 0, subReqId = 0, likeReqId = 0;
    uint32_t avatarReq = 0;
    scr::Watchdog wd;
    // Cleared when this screen is left. Callbacks that are not API requests
    // (player end, thumbnails) check it before touching the screen.
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);

    // Captions. The cues of one track are in PSRAM; the cue on the picture is looked up on
    // every tick (UI task) and rendered into an overlay layer only when it changes.
    bool capOn = false;                 // captions wanted (remembered in the settings)
    int capTrack = -1;                  // PlayInfo caption index of the cues in caps
    std::string capTlang;               // translation asked for that track ("" = none)
    pt::net::CaptionList caps;
    bool capLoading = false;
    bool capFailed = false;
    uint32_t capReqId = 0;
    size_t capHint = 0;                 // cue index found last time (findCue hint)
    int capShown = -2;                  // cue on the picture: -2 unknown, -1 none

    // Player menu (m). The rows are drawn as an overlay in video mode, by draw() in audio-only mode.
    bool menuOpen = false;
    MenuLevel menuLevel = MenuLevel::Main;
    int menuBackFocus = 0;              // the main row that opened the current submenu
    ui::Sheet menuSheet;                // focus, Up/Down, Enter and Back (Sheet::handleEvent)
    std::vector<MenuRow> menuRows;      // what each row of menuSheet does

    // The large pause/play icon over the picture, after a pause or resume: until this time (0: none).
    uint32_t flashUntil = 0;
    // The pause save point waits 200 ms, so the picture is redrawn with the icon first (playerKey, tick).
    uint32_t pauseSaveAt = 0;
    float pauseSavePos = 0;

    // Volume keys: presses in one direction within 400 ms count as a repeat.
    uint32_t volLastMs = 0;
    int volDir = 0;
    int volRepeat = 0;

    // Info page layout (page coordinates; y = 0 is the top of the scroll area).
    std::vector<Row> rows;
    std::vector<std::string> titleLines;
    std::vector<std::string> descLines;
    int contentH = 0;
    int relTop = 0;
    bool layoutValid = false;
    int focus = 0;             // index into rows
    int chSel = 0;             // channel row: 0 channel, 1 subscribe
    int actSel = 0;            // action row: 0 like, 1 watch later, 2 download, 3 share, 4 captions
    int scrollY = 0;
    bool descOpen = false;
    bool liked = false;
    bool subbed = false;
    bool watchLater = false;
    uint16_t* avatarPx = nullptr;
    int avatarW = 0, avatarH = 0;
    bool avatarRequested = false;
    uint32_t avatarRetryAt = 0;

    void load();
    void loadInfo();
    void startPlay();
    void fail(const std::string& msg, bool bot);
    void applyVideoLayer();
    void toggleInfo();
    void exitScreen();
    void goNext();
    void onPlayerEnded();
    void saveHistory();                 // the save point: the position as it is now
    void recordHistory(int pos);
    void playerKey(const InputEvent& ev);
    void infoKey(const InputEvent& ev);
    bool videoMenuForFocus(const InputEvent& ev);
    void moveFocus(int d);
    void ensureVisible(int i);
    void clampScroll();
    void horizontal(int d);
    void activate();
    void pressAction(int i);
    void toggleWatchLater();
    void toggleSubscribe();
    void openComments();
    void loadMore();
    void ensureLayout();
    void requestAvatar();
    void volumeStep(int d);
    void reopenWith(player::PlayerMode mode, int fps);
    void loadCaptionTrack(int track, const std::string& tlang);
    void selectCaptionTrack(int track, const std::string& tlang);
    void toggleCaptions();
    void updateCaptions();
    void showStateIcon();               // the large pause or play icon over the picture, for a second
    void clearStateIcon();
    void openMenu();
    void closeMenu();
    void menuKey(const InputEvent& ev);
    void menuSelect(int i);
    void enterSubmenu(MenuLevel level, int fromRow);
    void backToMain();
    void buildMenu();
    void refreshMenuLayer();
    void drawMenuOnCanvas(lgfx::LGFX_Sprite& c);
    void drawInfo(lgfx::LGFX_Sprite& c);
    void drawRelRow(lgfx::LGFX_Sprite& c, int idx, int y, bool focused);
    void drawMiniBar(lgfx::LGFX_Sprite& c);
    void drawAudio(lgfx::LGFX_Sprite& c);
    void drawEndCard(lgfx::LGFX_Sprite& c);
};
