// SPDX-License-Identifier: MIT
// Per-workspace MapSession on `canvas` layout workspaces, working-set hide/show,
// RENDER_PRE/POST loop, and polite close.
#pragma once

#include "agent.hpp"
#include "breadcrumb.hpp"
#include "dot_ground.hpp"
#include "edge_markers.hpp"
#include "group_chrome.hpp"
#include "level_transition.hpp"
#include "title_edit.hpp"
#include "tour_events.hpp"
#include "working_row.hpp"
#include "working_set.hpp"

#include "hypr_compat.hpp"
#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/config/shared/workspace/WorkspaceRule.hpp>
#include <hyprland/src/desktop/view/WLSurface.hpp>
#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/desktop/view/window/Window.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/plugins/PluginAPI.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopTimer.hpp>
#include <hyprland/src/managers/fullscreen/FullscreenTypes.hpp>
#include <hyprland/src/render/Context.hpp>

#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace omarchy::canvas {

struct TargetArrangement;  // canvas_algorithm.hpp
struct BreadcrumbPointer;  // render_chrome.hpp

struct CanvasTheme {
  uint32_t map_bg = 0x121110FFu;
  uint32_t map_dot = 0x2F2B28FFu;
  uint32_t titlebar_bg = 0x24283BFFu;
  uint32_t titlebar_fg = 0xC0CAF5FFu;
  // The ground's grid (themeFor sets the glasses' own).
  DotStyle dots;
  // The ground is the wallpaper under its dots, blurred while it moves, the dots white or black
  // against it (themeFor: everywhere but glasses in a glasses theme, where it stays black).
  bool wallpaper = false;
};

struct MonitorMapFrame {
  WorkspaceId workspace_id = 0;
  holodesk::canvas::Bounds draw_box;
  holodesk::canvas::Bounds map_viewport;
  holodesk::canvas::Presentation presentation;
  // The edge markers for windows off screen, from the same frame (kept while the Map fades out).
  std::vector<edge_markers::Marker> markers;
  // The part of map_viewport UI may use: on the glasses, inside their safe area (the markers keep
  // to it, and the breadcrumb keeps to its left edge and width); the whole view elsewhere.
  holodesk::canvas::Bounds ui_area;
  // The breadcrumb from the same frame (breadcrumb.hpp): shown while the workspace has a window
  // group; the groups from the top down to the level viewed, each with its title as shown. Kept
  // while the Map fades out. Its top is breadcrumb_top (breadcrumb::anchorTop): just under the
  // bar, above the Map's band, not ui_area's top.
  bool breadcrumb = false;
  double breadcrumb_top = 0.0;
  std::vector<std::pair<LevelId, std::string>> breadcrumb_path;
  double camera_x = 0.0;
  double camera_y = 0.0;
  bool drawn_this_frame = false;
  bool needs_next_frame = false;
  bool valid = false;
};

class MapSession {
 public:
  void install(HANDLE handle);
  void uninstall();

  // A workspace is a canvas workspace exactly when its tiled layout is `canvas`.
  bool isCanvasWorkspace(WorkspaceId ws_id) const noexcept;
  // `w` is on a tapestry workspace (its own workspace's layout, no workspace lookup).
  bool onTapestry(const PHLWINDOW& w) const noexcept;
  // `w` stays tiled however it comes to float: an app window on a tapestry (floating_policy.hpp).
  bool keepsTiled(const PHLWINDOW& w) const noexcept;
  // A window's first commit, before it maps (runtime.cpp's commitWindow hook).
  void onInitialCommit(PHLWINDOW w);
  // Any later commit (runtime.cpp's commitWindow hook): a tiled window in a tapestry's row whose
  // maximum size changed is laid out again, so the row keeps it to the new one.
  void onWindowCommit(PHLWINDOW w);
  bool isHiddenByCanvas(PHLWINDOW w) const noexcept;

  // Map controls (called by dispatch.cpp / input.cpp).
  bool toggleMap(PHLMONITOR mon = nullptr);
  bool openMap(PHLMONITOR mon = nullptr);
  bool closeMap(PHLMONITOR mon = nullptr);
  bool performAction(const std::string& action, PHLMONITOR mon = nullptr);
  // The omnibar launching an app that is open in this Map (`tapestry-map app ID...`): the app's
  // window focused last, among those whose app id is one of `app_ids`, has its card centred, then
  // goes to Working mode on its own. False, and the omnibar launches the app as usual, with no
  // Map open on `mon` or no such window there.
  bool bringAppWindow(std::span<const std::string> app_ids, PHLMONITOR mon = nullptr);
  // A notification's sender window (`hyprctl tapestry-map window ADDR`, the notifications plugin):
  // with the Map open on its tapestry, the camera glides to its card and the Map leaves with only
  // it. False (the shell focuses it as Omarchy does) for a window with no card in an open Map, or
  // an agent's. `how`: the tour's leave kind (an agent tab's go-to button brings the agent's own
  // window the same way, agentGoto).
  bool bringWindow(PHLWINDOW w, tour::Leave how = tour::Leave::kNotification);
  std::string statusJson() const;
  // `tapestry-agent cards WORKSPACE`: every card on that tapestry's Map, open or closed, as a JSON
  // array (agent_cards.cpp); `[]` for a workspace with no Map.
  std::string agentCardsJson(WorkspaceId ws_id) const;
  // `tapestry-agent place`: Map-only window `w`'s card to world `x`, `y`, or the nearest free spot
  // (WorkspaceCanvasState::placeCard). The card as `cards` prints it, or why not.
  std::string agentPlaceCard(const PHLWINDOW& w, double x, double y);
  // `tapestry-agent present`: Map-only window `w` into the working set right of `beside` (a working
  // window on its workspace; none: where a window picked back goes), focused only with `focus`.
  // `stow`: a working-set window back to the Map. Each replies the window's card, or why not.
  std::string agentPresent(const PHLWINDOW& w, const PHLWINDOW& beside, bool focus);
  std::string agentStow(const PHLWINDOW& w);
  // The agent verbs for window groups on workspace `ws_id` (agent_cards.cpp; the model's side is
  // WorkspaceCanvasState::agentCreateGroup and the rest): `group-create` (the new group as
  // group_report.hpp's agentGroupJson), `group-move` and `group-rename` ("ok"), `group-close`
  // ({"closing":[addresses]}, each asked to close politely), and `place WS gN X Y` (the group). Each
  // replies one line: that, or why not.
  std::string agentGroupCreate(WorkspaceId ws_id, std::span<const agent::Item> items, std::string_view title);
  std::string agentGroupMove(WorkspaceId ws_id, GroupId level, std::span<const agent::Item> items);
  std::string agentGroupRename(WorkspaceId ws_id, GroupId group, std::string_view title);
  std::string agentGroupClose(WorkspaceId ws_id, GroupId group);
  std::string agentPlaceGroup(WorkspaceId ws_id, GroupId group, double x, double y);
  // Per-window detail for every canvas workspace (live window, Hyprland vs. drawn sizes).
  std::string debugJson() const;
  // "map", "working", or "" when the focused monitor's workspace isn't a canvas.
  std::string focusedWorkspaceMode() const;

  // Queries for hooks, input router, and renderers.
  bool anyMapOpen() const noexcept;
  bool isMapOpenOn(PHLMONITOR mon) const noexcept;
  bool isWindowManagedInMap(PHLWINDOW w, PHLMONITOR mon) const noexcept;
  // Map (open, or holding its last frame while closing) draws this window instead of Hyprland.
  bool mapDrawsWindow(PHLWINDOW w, PHLMONITOR mon) const noexcept;
  bool isCanvasEligibleWindow(PHLWINDOW w) const noexcept;
  // The monitor whose open Map draws `w`: on its own card, or a dialog on its anchor's card.
  PHLMONITOR mapMonitorForWindow(PHLWINDOW w) const noexcept;
  // The window `w` stands for: for an agent dialog tapestry hid, its anchor, whose card
  // the Map draws it on and whose keys and damage it takes (on a card or out of view); else `w`.
  PHLWINDOW mapCardWindowFor(PHLWINDOW w) const noexcept;
  // The Hyprland window with plugin id `id`; never one for a window group's card (isGroupCard),
  // which is no window: nothing is drawn, closed, pruned, claimed or focused through it.
  PHLWINDOW findWindowById(WindowId id) const noexcept;
  WorkspaceCanvasState* activeMapStateForMonitor(PHLMONITOR mon) noexcept;
  const MonitorMapFrame* cachedFrame(PHLMONITOR mon) const noexcept;

  // Map-mode interaction helpers called by input.cpp.
  double nowMs() const noexcept;
  void onMapInputMutated(PHLMONITOR mon, WorkspaceCanvasState& state, double now);
  // Picks in the Map (input.cpp): whether any open Map holds one for `purpose`. Letting go of
  // SUPER sends each SUPER pick to focus mode (commitMapPicks); letting go of Shift makes each
  // Shift pick of two or more cards a window group and opens its title for typing
  // (commitGroupPicks).
  bool anyMapPick(PickPurpose purpose = PickPurpose::kFocusMode) const noexcept;
  void commitMapPicks();
  void commitGroupPicks();
  // The window group whose title is being typed in its card's title bar, on workspace `ws_id`'s
  // Map: a new group's, named as it is made, or one whose pencil was clicked. Only one at a time:
  // starting another keeps what was typed in the one before (endTitleEdit).
  void beginTitleEdit(WorkspaceId ws_id, GroupId group);
  struct GroupTitleEdit {
    WorkspaceId workspace = 0;
    GroupId group = 0;
    TitleEdit text;
  };
  const std::optional<GroupTitleEdit>& titleEdit() const noexcept { return title_edit_; }
  // A title is being typed on the Map open on `mon`, its group's card in the level shown: the
  // Map's keys go to it (input.cpp).
  bool titleEditOn(PHLMONITOR mon) const noexcept;
  // A key for the title being typed (group_chrome.hpp's TitleKey; `text` what it types). Enter,
  // and a SUPER or Alt chord, keep the title; Esc puts it back as it was. False, changing nothing,
  // with no title being typed.
  bool editTitle(TitleKey key, std::string_view text);
  // The typing ends: `keep` names the group what was typed (trimmed; nothing typed leaves it
  // untitled), else its title stays as it was.
  void endTitleEdit(bool keep);
  // Counts the title edits begun and ended, so a key repeating into one never types into the next
  // (input.cpp's repeat checks it is unchanged).
  uint64_t titleEditGeneration() const noexcept { return title_edit_generation_; }
  // The cards `items` on `mon`'s Map are about to go into a window group (made of them, or joined
  // by one): each is drawn shrinking from where it is now into its thumbnail on the group's card
  // over kGroupBlendMs (GroupBlend).
  void noteGroupBlend(PHLMONITOR mon, std::span<const WindowId> items);
  // The onboarding tour's events on Hyprland's event socket (tour_events.hpp): tapestry>>KIND,WS,...
  void postTourEvent(std::string_view kind, WorkspaceId ws, std::vector<std::string> extra = {});
  // A pan of the Map on this monitor ended (or, for a wheel, happened).
  void postMapPan(PHLMONITOR mon);
  // A Map card's drag ended with the card somewhere new.
  void postCardMoved(PHLMONITOR mon, WindowId window);
  // `hyprctl tapestry-cards`: the focused monitor's Map cards.
  std::string cardsJson();
  // `hyprctl tapestry-tour-highlight`: the windows the onboarding tour points at, which
  // RENDER_POST_WINDOWS outlines where they are on each frame (tour::parseHighlights). False,
  // changing nothing, when refused.
  bool setTourHighlights(std::string_view arg);
  // `hyprctl tapestry-map arrive TITLE`: the next window with exactly this title, within a few
  // seconds, opens Map-only on its tapestry (tour::Arrivals). False when refused.
  bool expectMapOnly(std::string title);
  // `focus`: the first window selected takes the keyboard (not when it has it already).
  void applyWorkingSetDiff(WorkspaceId ws_id, PHLMONITOR mon, const WorkingSetDiff& diff, bool focus = true);
  // Moving between window groups' levels in the Map on `mon` (the keys, swipes and clicks of
  // input.cpp; the omnibar's jump): `result` is what one of `st`'s navigator moves (up, down, enter,
  // escape) returned, made on the Map open on `mon`; this does Hyprland's side of it. `st` must be
  // activeMapStateForMonitor(mon); for any other state nothing is done but unfreezing its
  // workspace's layout after a close or commit, and the call returns false. kSwitchedLevel
  // (or any move that left another level viewed): the Map shows the level now viewed, sized to the
  // work area with its cards at their windows' sizes. kCloseMap: the Map closes as Esc closes it.
  // kCommitted: it leaves with the diff as with a pick, `how` saying how for the tour's events.
  // kNone: nothing. True when the Map changed level or closed.
  bool applyNavigation(PHLMONITOR mon, WorkspaceCanvasState& st, const NavResult& result,
                       tour::Leave how = tour::Leave::kDismiss);
  void leaveMapWithOnly(PHLMONITOR mon, WorkspaceId ws_id, WorkspaceCanvasState& st, WindowId wid,
                        tour::Leave how);
  void damageMapViewport(PHLMONITOR mon);
  void damageNativeSurfaceInMap(PHLMONITOR mon, PHLWINDOW w, SP<Desktop::View::CWLSurface> hl,
                                SP<CWLSurfaceResource> surface);

  // Theme config owned by dispatch.cpp via addConfigValueV2.
  CanvasTheme& theme() noexcept { return theme_; }
  const CanvasTheme& theme() const noexcept { return theme_; }
  // The theme as one monitor draws it: XREAL glasses keep the dark ground (glasses_island.cpp).
  CanvasTheme themeFor(PHLMONITOR mon) const noexcept;
  // Where the dots sit on this monitor now: its map_viewport and camera (draw_box is the working
  // area). The bar island's strip carries the ground on with it, so the dots line up across it.
  MonitorMapFrame groundPhase(PHLMONITOR mon);

  // Helper to compute monitor working area excluding reserved bar insets (global & local).
  static holodesk::canvas::Bounds workingAreaLocal(PHLMONITOR mon) noexcept;
  static holodesk::canvas::Bounds workingAreaGlobal(PHLMONITOR mon) noexcept;

  // An xdg toplevel's parent was just set (runtime.cpp's setNewParent hook, after Hyprland's own
  // code): `w` may be an agent's window whose parent came only after it opened.
  void onToplevelParentSet(PHLWINDOW w);

 private:
  void onWindowOpenEarly(PHLWINDOW w);
  // The Map on `mon` (showing `ws_id`, `st`) leaves with `diff`, a selection the model made
  // (consumeMapSelectionIfReady, selectOnly, the navigator's kCommitted): it starts closing if it
  // was open (`was_open`) and is closed now, and a committed diff is tiled and focused, the
  // fullscreen window put back if it alone was picked. `how` is the tour's name for a committed
  // leave; one with nothing committed is a dismiss. `focus` as applyWorkingSetDiff's.
  void leaveMapWith(PHLMONITOR mon, WorkspaceId ws_id, WorkspaceCanvasState& st, const WorkingSetDiff& diff,
                    bool was_open, tour::Leave how, bool focus = true);
  // Hyprland's side of the Map closing with nothing picked (the navigator's kCloseMap, which closed
  // the model's Map already): `diff.to_hide` hidden, then focus back on the working set.
  void finishMapClose(PHLMONITOR mon, WorkspaceId ws_id, WorkspaceCanvasState& st, const WorkingSetDiff& diff);
  // The Map on `mon` now views another level: its engine gets the work area and its cards their
  // windows' sizes at once, rather than at the next frame, so a FrameWindow just after it lands.
  // `cut`: any move between levels running on `mon` stops, and the level shows at once (a level a
  // group op changed); navigation starts its own move first (beginLevelSwitch) and keeps it.
  void showViewedLevel(PHLMONITOR mon, WorkspaceId ws_id, WorkspaceCanvasState& st, bool cut = true);
  // A window left `ws_id`'s Map (closed, moved, floated, pruned): if it was the last of the window
  // group the open Map showed, the Map shows the level that held it (showViewedLevel).
  void followViewChange(WorkspaceId ws_id, WorkspaceCanvasState& st, const WindowRemoveOutcome& outcome);
  // Posts map-close with how it was left and the working set it left with.
  void postMapLeft(WorkspaceId ws, const WorkspaceCanvasState& st, tour::Leave how);
  // True while commitMapPicks runs, so the Map's leave says it was a SUPER pick.
  bool committing_picks_ = false;
  // beginTitleEdit's group: until its Map closes or the group goes (dropStaleTitleEdit).
  std::optional<GroupTitleEdit> title_edit_;
  // A title edit whose group is no longer shown (the Map closed or left its level, the group went)
  // ends, keeping what was typed, as a click elsewhere would.
  void dropStaleTitleEdit();
  // Redraws the Map the title being typed is on.
  void damageTitleEdit();
  uint64_t title_edit_generation_ = 0;
  // Per workspace, the cards on their way into a group's card (noteGroupBlend).
  std::map<WorkspaceId, GroupBlend> group_blends_;
  // What the group cards' drawing keeps between frames, for Maps that closed and groups that went:
  // their title widths (render_chrome.cpp) and blends.
  void pruneGroupChrome();
  // A Map just closed (finishMapClose, leaveMapWith): what the open Map's input kept goes.
  void mapClosed();
  // The tour's highlights, and per monitor the boxes they were drawn at last, so a highlight that
  // moves (or goes) is damaged where it was as well as where it is.
  std::vector<tour::Highlight> tour_highlights_;
  tour::Arrivals arrivals_;
  // Windows that matched an arrival, between onWindowOpenEarly and onWindowOpen.
  std::vector<PHLWINDOWREF> arrived_;
  // The maximum size each tiled row window asked for last (onWindowCommit).
  row::MaxSizeWatch<WindowId> max_sizes_;
  std::map<Monitor::CMonitor*, std::vector<holodesk::canvas::Bounds>> tour_drawn_;
  // Where a highlighted window is on `mon` this frame (monitor-local logical px): its Map card
  // while the Map (or the Map as it closes) shows there, else the window itself on the
  // monitor's workspace. Nothing when it isn't shown there.
  std::optional<holodesk::canvas::Bounds> tourHighlightBox(PHLMONITOR mon, WindowId id, const PHLWINDOW& w);
  // The highlights on `mon` this frame, each with its label.
  std::vector<std::pair<holodesk::canvas::Bounds, std::string>> tourHighlightsOn(PHLMONITOR mon);
  void damageTourHighlights(PHLMONITOR mon);

  void onWindowOpen(PHLWINDOW w);
  void onWindowClose(PHLWINDOW w);
  void onWindowMoveToWorkspace(PHLWINDOW w, PHLWORKSPACE ws);
  void onWindowFloating(PHLWINDOW w);
  void tileAtOpen(PHLWINDOW w);
  void floatLateDialog(PHLWINDOW w);
  void onWindowActive(PHLWINDOW w, Desktop::eFocusReason reason);
  bool keepFocusFromAgent(PHLWINDOW w, Desktop::eFocusReason reason);
  void onWorkspaceActive(PHLWORKSPACE ws);
  void onWindowFullscreen(PHLWINDOW w);
  void onMonitorRemoved(PHLMONITOR mon);
  void onRenderStage(hc::RenderStageEvent event);

  void adoptWorkspaceWindows(WorkspaceId ws_id, PHLMONITOR mon, double now);
  void attachWorkspaceIdListener(PHLWORKSPACE ws);
  void handleWorkspaceIdChanged(PHLWORKSPACE ws, WorkspaceId old_id);
  void renumberGroupChrome(WorkspaceId old_id, WorkspaceId new_id);
  void carryCanvasLayout(PHLWORKSPACE ws, WorkspaceId new_id);
  void addCarriedLayoutRule(PHLWORKSPACE ws, WorkspaceId id);
  void dropCarriedLayout(hc::Workspace* ws);
  void reapplyCarriedLayouts();
  PHLWORKSPACE findNumberedWorkspace(WorkspaceId ws_id) const;
  void hideWindow(PHLWINDOW w);
  void pruneDeadWindows(WorkspaceId ws_id, WorkspaceCanvasState& state, double now);
  void pruneNonCanvasWorkspaces();
  void drawWorkingGround(Render::CRenderContext& ctx, PHLMONITOR mon);
  void restoreFullscreen(WorkspaceId ws_id, const std::optional<std::vector<WindowId>>& picked);
  std::optional<TargetArrangement> resolveArrangement(const WorkingArrangement& a);
  // Tell the Map viewed each window's real size, so every card takes its window's shape
  // (canvas-core native windows), and hold window groups' cards at their fixed size
  // (nativeCardConstraints). Republishes only when a size or the viewed level changed.
  void publishNativeSizes(WorkspaceId ws_id, WorkspaceCanvasState& state, double now);
  // Lay the working set's cards out the way dwindle tiles them (see arrangeMapLikeTiles).
  void arrangeWorkingSet(WorkspaceId ws_id, WorkspaceCanvasState& state, double now, bool force);
  // The card a Map-only window gets on that workspace's Map, in world units (its window's size).
  std::optional<std::pair<double, double>> mapCardSizeFor(WorkspaceId ws_id, PHLWINDOW w) const;
  void showWindow(PHLWINDOW w);
  void refreshMonitor(PHLMONITOR mon);
  bool politeCloseWindow(PHLWINDOW w);  // false when it couldn't be asked to close
  // After an agent's group op on `ws_id` (agent_cards.cpp), as onMapInputMutated after the Map's
  // own: a title being typed for a group that went ends, the group chrome kept for gone groups goes,
  // and a Map open there shows the level now viewed (`viewed_before` was the one before the op) and
  // is redrawn.
  void afterAgentGroupOp(WorkspaceId ws_id, WorkspaceCanvasState& st, LevelId viewed_before);
  void resolveX11CloseHelpers();

  HANDLE handle_ = nullptr;
  WorkspaceCanvasManager manager_;
  CanvasTheme theme_;
  std::map<WindowId, PHLWINDOWREF> windows_by_id_;
  std::map<Monitor::CMonitor*, MonitorMapFrame> frames_;
  std::map<hc::Workspace*, std::pair<WorkspaceId, CHyprSignalListener>> ws_id_listeners_;
  std::vector<CHyprSignalListener> listeners_;
  // Windows opening that are an agent's (onWindowOpenEarly), until their open event (onWindowOpen).
  struct AgentOpen {
    PHLWINDOWREF window;
    PHLWORKSPACE created;  // a workspace made for it, to ready() once the window is on it
    // What a dialog among them belongs to (agentDialogAnchor): its parent as it opened, and the
    // window the open followed (agent::OpenDecision::follow).
    PHLWINDOWREF parent;
    PHLWINDOWREF followed;
  };
  std::vector<AgentOpen> agent_opens_;
  // Windows that opened while an agent held a claim and weren't the agent's, for a moment
  // (agent::kLateParentMs): one whose parent comes in that time is decided again with it
  // (onToplevelParentSet).
  agent::RecentOpens<PHLWINDOWREF> recent_opens_;
  // Windows a rule floated that tileAtOpen tiled, until they close: one that names its parent
  // later is a dialog, and floats again (floatLateDialog).
  std::vector<PHLWINDOWREF> tiled_at_open_;
  // Dialogs an agent's app opened floating, a file chooser say, each following the
  // window it belongs to, its anchor. While the anchor is on the dialog's workspace and in the Map
  // (Map-only, or any card while a Map is open there) the dialog is hidden too and drawn on the
  // anchor's card; it shows again with the anchor, centred on its tile. While that tile is
  // scrolled out of view the dialog is hidden as well (drawn nowhere). Tracked, claimed or not,
  // until either closes or the user tiles the dialog.
  struct AgentDialog {
    PHLWINDOWREF dialog;
    PHLWINDOWREF anchor;
    bool hidden_by_tapestry = false;  // to show again; never one something else hid
    // The anchor's tile (position, size) the dialog was last centred on (placeAgentDialog): it
    // moves again only when the tile does, so a dialog the user drags stays where they put it.
    std::optional<std::pair<Vector2D, Vector2D>> placed_for;
    // Its anchor's tile is scrolled out of view (nextOutOfView), so it is hidden.
    bool out_of_view = false;
  };
  std::vector<AgentDialog> agent_dialogs_;
  AgentDialog* findAgentDialog(const PHLWINDOW& dialog);
  const AgentDialog* findAgentDialog(const PHLWINDOW& dialog) const;
  // The workspace number `w` belongs to here: the canvas state owning it, else its workspace's.
  std::optional<WorkspaceId> workspaceNumberOf(const PHLWINDOW& w) const;
  PHLWINDOW agentDialogAnchor(PHLWINDOW w, const AgentOpen& open) const;
  // Bring every tracked dialog in line with its anchor: hidden while it belongs on the anchor's
  // card (agentDialogOnCard) or the anchor's tile is out of view, shown otherwise and centred on
  // the tile (placeAgentDialog); closed ones stop being tracked. Cheap enough to run every frame
  // (the list is tiny).
  void syncAgentDialogs();
  // Whether `dialog` belongs on `anchor`'s card now: both on one workspace, and the anchor
  // Map-only there or a card of a Map open there.
  bool agentDialogOnCard(const PHLWINDOW& dialog, const PHLWINDOW& anchor) const;
  // Centre a shown dialog on its anchor's tile (where the layout is taking it), inside the
  // monitor's working area, when that tile isn't the one it was last centred on. Only for a tile
  // of the working set on a tapestry, on the dialog's workspace, and never while the user drags it.
  void placeAgentDialog(AgentDialog& entry, const PHLWINDOW& dialog, const PHLWINDOW& anchor);
  // The dialog that had keyboard focus as the Map opened on each workspace, for closeMap to give
  // it back when it shows again.
  std::map<WorkspaceId, PHLWINDOWREF> map_dialog_focus_;
  // Show `entry`'s dialog again if tapestry hid it, and clear the flag. `closing`: the dialog is
  // unmapping, so only its hidden flag is cleared.
  void showAgentDialog(AgentDialog& entry, bool closing);
  // Stop tracking the dialogs `forget` picks, each shown first if tapestry hid it. `closing`: a
  // window unmapping now (its own entry only clears the flag).
  void forgetAgentDialogs(const std::function<bool(const AgentDialog&)>& forget,
                          const PHLWINDOW& closing = nullptr);
  // Focus on a Map-only window, or an agent dialog tapestry hid, moves (later, outside Hyprland's
  // focus change) to a shown tile on `ws_id`, one in view first and never the dialog's own window,
  // without scrolling the row; else to the Map there, else nowhere.
  void moveFocusOffHidden(WorkspaceId ws_id);
  // Focus landed on `dialog`, hidden by tapestry while `anchor` is in the working set (on its card
  // in an open Map, or its tile out of view). Hyprland's own refocusing drops it
  // (dropAgentDialogFocus); the user's choice brings the dialog back on screen, keeping focus: the
  // Map closes, and the row scrolls to the tile (revealInRow).
  void focusHiddenDialog(const PHLWINDOW& dialog, const PHLWINDOW& anchor, Desktop::eFocusReason reason);
  // Keyboard focus off a dialog tapestry hid, so no key reaches a window the user can't see: onto
  // nothing while it is on the card of an open Map (as openMap leaves it), else moveFocusOffHidden.
  void dropAgentDialogFocus(const PHLWINDOW& dialog, const PHLWINDOW& anchor);
  uint64_t pending_dialog_focus_seq_ = 0;
  // The Map draws each dialog tapestry hid for `anchor` on `card`, the anchor's card.
  void drawAgentDialogs(Render::CRenderContext& ctx, PHLMONITOR mon,
                        const holodesk::canvas::PresentedCard& card, PHLWINDOW anchor,
                        const holodesk::canvas::Bounds& draw_box, const CanvasTheme& theme);
  // Canvas layout rules for workspaces Omarchy renumbered onto a number without a layout.
  struct CarriedLayout {
    WP<hc::Workspace> workspace;
    WorkspaceId id = 0;
    SP<Config::CWorkspaceRule> rule;
  };
  std::map<hc::Workspace*, CarriedLayout> carried_layouts_;
  uint64_t pending_monitor_reconcile_seq_ = 0;

  // The window Map took out of fullscreen on each workspace, and the modes it had.
  std::map<WorkspaceId, std::pair<WindowId, Fullscreen::SFullscreenMode>> fullscreen_restore_;
  // After Map closes, its last frame stays up until the newly tiled apps have drawn at their
  // tile sizes (or a short deadline), so Hyprland never shows an app's old-size buffer in a
  // full tile with the wallpaper around it.
  struct CloseHold {
    WorkspaceId workspace = 0;
    double deadline_ms = 0;
    MonitorMapFrame frame;
    // Dialogs hidden with their windows when it began: one shown as its window is
    // picked waits with it, not appearing over the held Map before that window's tile.
    std::vector<PHLWINDOWREF> waiting_dialogs;
    bool waits(const PHLWINDOW& w) const {
      return w && std::ranges::any_of(waiting_dialogs, [&](const PHLWINDOWREF& d) { return d.lock() == w; });
    }
  };
  std::map<Monitor::CMonitor*, CloseHold> close_holds_;
  void beginCloseHold(PHLMONITOR mon, WorkspaceId ws_id);
  bool closeHoldActive(PHLMONITOR mon);
  void riseFromCards(PHLMONITOR mon, const CloseHold& hold);
  // Opening the Map: each window of the working set shrinks from its tile (monitor-local) into
  // its card while the other cards fade in, on Hyprland's windowsMove curve, like the rise out.
  struct OpenDescent {
    WorkspaceId workspace = 0;
    std::map<WindowId, holodesk::canvas::Bounds> tiles;
    PHLANIMVAR<float> progress;
  };
  std::map<Monitor::CMonitor*, OpenDescent> descents_;
  void beginDescent(PHLMONITOR mon, WorkspaceId ws_id, std::map<WindowId, holodesk::canvas::Bounds> tiles);
  // How far the descent on `mon` has got (0 to 1; a springy curve can pass 1), while it runs.
  std::optional<double> descentProgress(PHLMONITOR mon, WorkspaceId ws_id);
  // Leaving the Map: the cards that don't go back to work fade out from the moment it closes,
  // through the hold and under the windows rising into their tiles, over windowsMove's duration.
  struct CloseFade {
    WorkspaceId workspace = 0;
    MonitorMapFrame frame;  // the Map as it closed: where those cards stay while they fade
    PHLANIMVAR<float> progress;
  };
  std::map<Monitor::CMonitor*, CloseFade> close_fades_;
  // Moving between window-group levels in the open Map (level_transition.hpp): where the level left
  // drew everything, its cards (their title bars on the way), its breadcrumb and edge markers (they
  // fade out), the ground's camera there, and the move's progress on windowsMove. `drawn` and
  // `camera_x`/`camera_y` are what the last frame drew, where a switch made before this one is over
  // starts from.
  struct LevelSwitch {
    WorkspaceId workspace = 0;
    level_transition::Places from;
    std::map<holodesk::canvas::Id, holodesk::canvas::PresentedCard> cards;
    MonitorMapFrame from_frame;
    double from_camera_x = 0.0, from_camera_y = 0.0;
    PHLANIMVAR<float> progress;
    std::vector<level_transition::Drawn> drawn;
    double camera_x = 0.0, camera_y = 0.0;
  };
  std::map<Monitor::CMonitor*, LevelSwitch> level_switches_;
  // Navigation is about to show another level of `ws_id`'s open Map on `mon` (applyNavigation): the
  // switch starts from the frame drawn last, or from where a running one drew things last.
  void beginLevelSwitch(PHLMONITOR mon, WorkspaceId ws_id, const WorkspaceCanvasState& st);
  // How far the switch on `mon` has got: {the move, on windowsMove's curve; the fade, even}. None
  // once it is over or isn't this workspace's (then it is dropped).
  std::optional<std::pair<double, double>> levelSwitchProgress(PHLMONITOR mon, WorkspaceId ws_id);
  // The switch's frame in place of the Map's ground and cards (RENDER_PRE_WINDOWS).
  void drawLevelSwitch(Render::CRenderContext& ctx, PHLMONITOR mon, MonitorMapFrame& frame,
                       const WorkspaceCanvasState& st, const CanvasTheme& theme, double move, double fade);
  // Where the pointer is for the breadcrumb `frame` shows (its link under the pointer lights up).
  BreadcrumbPointer breadcrumbPointerOn(PHLMONITOR mon, const MonitorMapFrame& frame,
                                        const WorkspaceCanvasState& st);
  void beginCloseFade(PHLMONITOR mon, WorkspaceId ws_id, const MonitorMapFrame& frame);
  // The opacity left on those cards (1 down to 0) while the fade on `mon` runs.
  std::optional<double> closeFadeOpacity(PHLMONITOR mon, WorkspaceId ws_id);
  void drawCloseFade(Render::CRenderContext& ctx, PHLMONITOR mon);
  uint64_t pending_focus_fix_seq_ = 0;
  uint64_t pending_agent_focus_seq_ = 0;
  // A window bringAppWindow or bringWindow centred in the Map, until the camera reaches it.
  struct PendingBring {
    PHLMONITORREF monitor;
    WorkspaceId workspace = 0;
    WindowId window = 0;
    tour::Leave how = tour::Leave::kLaunch;
  };
  std::optional<PendingBring> pending_bring_;
  SP<CEventLoopTimer> bring_timer_;
  // Glide the open Map on `mon` to `wid`'s card (showing its level first), then leave with only it.
  void bringToCard(PHLMONITOR mon, WorkspaceId ws_id, WorkspaceCanvasState& st, WindowId wid,
                   tour::Leave how);
  void finishBring();
  // Windows tapestry gave no initial focus (an agent's; hc::setNoInitialFocus), to take it back on unmap.
  std::vector<PHLWINDOWREF> agent_no_initial_focus_;
  // Windows the Map was drawing as they closed, which tapestry closed without Hyprland's close
  // animation (onWindowClose). endQuietCloses takes that back once the close is over.
  std::vector<PHLWINDOWREF> quiet_closes_;
  void endQuietCloses();

  // Resolved via HyprlandAPI::findFunctionsByName (0 hooks) for polite X11 WM_DELETE_WINDOW close.
  void* xwm_window_for_xid_ = nullptr;
  void* xwm_send_wm_message_ = nullptr;
};

extern MapSession g_session;

}  // namespace omarchy::canvas
