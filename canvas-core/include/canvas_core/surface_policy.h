#ifndef HOLODESK_CORE_LAYOUT_SURFACE_POLICY_H_
#define HOLODESK_CORE_LAYOUT_SURFACE_POLICY_H_
#include <cstddef>
#include <cstdint>
#include <set>
#include <utility>
#include <vector>

#include "canvas_core/layout_types.h"
namespace holodesk::canvas {
// All stamps use the adapter's same monotonic clock, in microseconds. Delivery
// may follow the deadline; the successful frame itself must be on time.
struct SurfacePresentationTiming {
  std::int64_t started_us = 0, presented_us = 0, delivered_us = 0, wait_us = 0;
  bool IsOnTime() const;
};
// New capture/presentation requests stop at the deadline, even when an earlier
// visual-state acknowledgement was delayed in transit.
bool CanRequestSurfacePresentation(std::int64_t started_us, std::int64_t now_us,
                                   std::int64_t wait_us);
// Request serial and native content extent come from the existing adapter job
// and the current core destination. A resize may keep generation/document.
struct SurfacePresentationRequest {
  std::uint64_t ticket = 0;
  Id generation = 0, document = 0;
  int width = 0, height = 0;
  // `any_size` accepts the same ticket at another positive size, for a window
  // that follows its card's size (see SurfacePolicy::FollowsCardSize).
  bool Matches(const SurfacePresentationRequest& current,
               bool any_size = false) const;
};

// A retained sample keeps its own aspect ratio in a content rectangle of any
// size: it is never stretched on one axis. `page_width` is the on-screen width
// of the page the sample shows (zero fills the content width). The result is
// anchored at the content origin; the caller clips it to the content. A
// sample within one DIP of its target width at `device_scale` (edge rounding)
// keeps its own pixels, so it is drawn one-to-one without resampling.
Bounds RetainedSampleBounds(Bounds content, double sample_width,
                            double sample_height, double page_width = 0,
                            double device_scale = 0);
// Pixel size of one retained sample capture.
struct SamplePixels {
  int width = 0, height = 0;
  bool operator==(const SamplePixels&) const = default;
};
// Largest retained sample on either axis.
inline constexpr int kMaximumSampleAxis = 4096;
// Bound for samples that only carry motion back to a live page.
inline constexpr int kMotionSampleAxis = 1024;
// The device-pixel box a retained sample may fill. In Map that is the box
// Map shows it in at rest: the window's `content` rectangle (DIP, rounded as
// its view is) at `device_scale`, so a large window on a Retina display is
// never scaled up from a small capture. Focus and Multitask samples only
// carry motion.
SamplePixels RetainedSampleBound(Mode destination, Bounds content,
                                 double device_scale);
// A sample keeps the page's own raster: its document viewport (`width` x
// `height` DIP) in device pixels, scaled down uniformly only to fit `maximum`.
// A page shaped like `maximum` (within one DIP of edge rounding) fills it
// exactly.
// A window's on-screen size never sets it: a page captured while live in Map
// is shown shrunk by the zoom, and that size would leave too few pixels.
SamplePixels RetainedSampleCaptureSize(double width, double height,
                                       double device_scale, SamplePixels maximum);

class SurfacePolicy {
 public:
  // Map renders at most this many pages at once to capture missing samples.
  static constexpr std::size_t kMaxSampleRenders = 2;
  explicit SurfacePolicy(bool live_map = false);
  ~SurfacePolicy();
  SurfacePolicy(const SurfacePolicy&);
  SurfacePolicy& operator=(const SurfacePolicy&);
  SurfacePolicy(SurfacePolicy&&) noexcept;
  SurfacePolicy& operator=(SurfacePolicy&&) noexcept;
  // Map presents retained samples. Only the window being resized renders live;
  // a page without a current sample (missing, or captured at a size other
  // than its card's) is queued to render once, unseen, at the card size.
  // Focus and Multitask present their live destinations.
  void Reconcile(const Layout&, bool retry_unavailable = true);
  // The Map window under a resize gesture, or zero. Applies on Reconcile.
  void SetInteraction(Id window) { interaction_ = window; }
  Id interaction() const { return interaction_; }
  // The window under a Map resize renders at each size its card takes. Its
  // handoff is not tied to one of them: the first frame it presents at any
  // size makes it live, and from then on it follows its card.
  bool FollowsCardSize(Id window) const;
  // Map explains a missing sample only once its one render has failed or the
  // budget evicted it. A queued or in-flight render shows the page surface.
  bool SampleUnavailable(Id window) const;
  // Map has settled with `visible` on screen. Queued sample renders start only
  // here, and as earlier ones finish while Map stays settled, so repeated
  // resizes during a gesture or motion capture once, at the final size. An
  // off-screen page has no frame to capture: its render waits, and one whose
  // window left the screen before its frame arrived returns to the queue.
  void MapSettled(std::set<Id> visible);
  // Updates live Map eligibility from the current, camera-composed frame.
  void SetMapVisibility(const Layout&, std::set<Id> visible);
  // An in-flight capture may finish during input, but it must not start the
  // next queued render until the engine reports a settled Map again.
  void MapUnsettled() { settled_ = false; }
  // Retry only this failed owner if the current layout wants it live. Map,
  // background and covered stack members stay dormant; other failures retain
  // their generation. Repeated calls cannot restart an in-flight handoff.
  bool RetryUnavailableWindow(const Layout&, Id window);
  // A live source that will move/fade needs one retained frame before native
  // animation. Destination resumption remains a separate, later generation.
  bool RetainForMotion(Id window);
  // `captured` is the page viewport (DIP) a successful capture shows, when
  // known. In Map a capture of a page laid out at another size (Focus,
  // Multitask) is stale until the page renders once at its card size.
  bool Ready(Id window, Id generation, Id document, bool success,
             Bounds captured = {});
  // The page finished loading after its Map sample was captured: keep showing
  // that sample and render once more at the card size.
  void RefreshSample(Id window);
  // The preview lost its image without a document change (an aborted
  // navigation, a cleared view): the sample is missing, never "unavailable".
  void SampleLost(Id window);
  // The viewport (DIP) each Map window's page lays out at, from the engine.
  void SetMapExtents(std::map<Id, Bounds> extents) { map_extents_ = std::move(extents); }
  // Expiry keeps only a resume's exact identity eligible for its already-issued
  // successful presentation receipt. Explicit failure through Ready is terminal.
  bool Expire(Id window, Id generation, Id document);
  bool CanReceivePresentation(const Layout&, Id window, Id generation,
                              Id document) const;
  // A live resume becomes kLive. A Map sample render's on-time frame instead
  // starts the capture of that frame (kRetainPending), never a live window.
  bool Presented(const Layout&, Id window, Id generation, Id document,
                 const SurfacePresentationTiming&);
  void DocumentChanged(Id window);
  void PreviewEvicted(Id window);
  void Reset(const Layout&);
  const std::map<Id, Surface>& surfaces() const { return surfaces_; }

 private:
  struct ExpiredResume {
    Id generation = 0, document = 0;
  };
  struct Destinations {
    std::set<Id> existing, live, preview;
  };
  Destinations Plan(const Layout&) const;
  bool Stale(Id window, const Surface&) const;
  // Queue a Map page for one sample render at its current card size.
  void RequestSampleRender(Id window);
  void CancelSampleRender(Id window, Surface&);
  void StartSampleRenders();
  std::map<Id, Surface> surfaces_;
  std::map<Id, ExpiredResume> expired_resumes_;
  std::vector<Id> sample_renders_;
  // Map card sizes from the last reconciliation, and the size each in-flight
  // render is for; `sampled` keeps describing the sample still on screen.
  std::map<Id, Bounds> card_sizes_, render_sizes_, map_extents_;
  // Pages presented live in Map, laid out at their card size.
  std::set<Id> live_in_map_;
  std::set<Id> visible_;
  Id next_generation_ = 1, interaction_ = 0;
  bool live_map_;
  bool map_ = false, settled_ = false;
};
}  // namespace holodesk::canvas
#endif
