# lib.sh: helpers the guest-side demo scripts share (sourced, not run).

# Addresses of the browser's windows, one a line.
browser_windows() { hyprctl clients -j | jq -r '.[] | select(.class | test("chrom"; "i")) | .address'; }

# open_window URL: open URL in a new window of the demo browser; prints the new window's address
# (empty when none appeared within 25 s).
open_window() {
  local before addr=""
  before=$(browser_windows)
  "$DEMO_HERE/browser.sh" open "$1"
  for _ in $(seq 1 100); do
    addr=$(comm -13 <(sort <<<"$before") <(browser_windows | sort) | head -n 1)
    [[ -n $addr ]] && break
    sleep 0.25
  done
  echo "$addr"
}

# close_window ADDR (Hyprland 0.57's Lua dispatcher syntax), and wait until it is gone: Hyprland
# may give the next window the same address, which open_window would take for an old one.
close_window() {
  hyprctl dispatch "hl.dsp.window.close({ window = \"address:$1\" })" >/dev/null || true
  for _ in $(seq 1 40); do
    hyprctl clients -j | jq -e --arg a "$1" 'any(.[]; .address == $a)' >/dev/null || return 0
    sleep 0.25
  done
}

window_title() { hyprctl clients -j | jq -r --arg a "$1" '.[] | select(.address == $a) | .title'; }

# page_text ADDR: the window's accessible text (hypruse ui), empty without hypruse.
page_text() {
  command -v hypruse >/dev/null || return 0
  timeout 30 hypruse ui --window "$1" 2>/dev/null || true
}

# classify TEXT (title + page text, lowercased): the first rule that matches wins.
classify() {
  local t=$1
  case $t in
    *"unusual traffic"* | *"/sorry/"* | *"our systems have detected"*) echo unusual-traffic ;;
    *captcha* | *"verify you are human"* | *"are you a robot"* | *"press & hold"* | *"press and hold"* | *"not a robot"* | *"human verification"* | *"checking your browser"* | *"just a moment"*) echo captcha ;;
    *"access denied"* | *"403 forbidden"* | *"you don't have permission"* | *"request blocked"* | *"been blocked"* | *"error 1020"* | *"pardon our interruption"*) echo access-denied ;;
    *"before you continue"* | *"consent.google"* | *"we use cookies"*"accept"* | *"accept all"*"reject all"*) echo consent ;;
    *"sign in to continue"* | *"log in to continue"* | *"please log in"* | *"login required"*) echo login-wall ;;
    *"this site can"*"t be reached"* | *"err_"* | *"no internet"*) echo not-loaded ;;
    *) echo ok ;;
  esac
}

