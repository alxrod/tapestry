#ifndef HOLODESK_CORE_LAYOUT_INPUT_REDUCER_H_
#define HOLODESK_CORE_LAYOUT_INPUT_REDUCER_H_
namespace holodesk::canvas {
class CommandTap {
 public:
  // `map_key` is the configured Map key; every other key cancels its tap.
  bool Key(bool map_key, bool down, bool repeat,
           bool other_modifier = false) {
    if (!map_key) {
      if (down) candidate_ = false;
      return false;
    }
    if (down) {
      if (!repeat) {
        held_ = true;
        candidate_ = !other_modifier;
      }
      return false;
    }
    const bool toggle = held_ && candidate_;
    held_ = false;
    candidate_ = false;
    return toggle;
  }
  void OtherInput() { candidate_ = false; }
  void Cancel() {
    held_ = false;
    candidate_ = false;
  }

 private:
  bool held_ = false, candidate_ = false;
};
}  // namespace holodesk::canvas
#endif
