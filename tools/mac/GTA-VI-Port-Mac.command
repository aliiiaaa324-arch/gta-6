#!/bin/bash
# GTA VI Port on a Mac: check this Mac, build the shader folder the iPhone port needs, or set up and play on this Mac.
#
#   Finder:    double-click this file (the first time: right-click it, then Open). If it does not open, in Terminal:
#              bash path/to/GTA-VI-Port-Mac.command          (drag the file into the Terminal window to type its path)
#   Terminal:  tools/mac/GTA-VI-Port-Mac.command [menu | check | iphone | mac | play]
#
#   check    what this Mac has and lacks for each of the two jobs below, and what each costs (nothing is installed or changed)
#   iphone   builds OUT/apple (spirv, dxbc, metal, bcpack): the translated shaders and the texture profile the iPhone app needs,
#            from your own game folder, with tools/ios/build_shader_corpus.py (hours; needs Homebrew python, llvm, spirv-tools and
#            spirv-cross). Any Mac works.
#   mac      the repository's own route to play on this Mac: tools/setup.sh (about 16 h and 36 GiB on the M4 Pro it was
#            written on) and then tools/play.sh. README: that route reaches gameplay at about 2 frames/s; one M4 Pro MacBook Pro
#            with 24 GB on macOS 27.0.1 is the only machine it has run on; runs end after 1-3 minutes.
#   play     tools/play.sh (after "mac" finished)
#
# The game files are only read, never copied, never uploaded. Nothing is installed for you: what is missing is listed with the
# exact command. Environment (for scripts): GTA_MAC_PACKAGE, GTA_MAC_EXE, GTA_MAC_OUT, GTA_MAC_YES=1 (do not ask),
# GTA_MAC_NO_GUI=1 (no dialogs; questions are asked in the terminal).
# Written for /bin/bash 3.2 (the one macOS ships). Tested: syntax and the check mode on a macOS CI runner; the long modes have not
# been run on a Mac by their author.
set -u
here="$(cd "$(dirname "$0")" && pwd)"
port="$(cd "$here/../.." && pwd)"
conf="$port/build/mac-launcher.conf"
export PATH="/opt/homebrew/bin:/opt/homebrew/opt/llvm/bin:/usr/local/bin:/usr/local/opt/llvm/bin:$PATH"

say() { printf '%s\n' "$*"; }
rule() { printf '\n== %s ==\n' "$*"; }
die() { printf 'GTA-VI-Port-Mac: %s\n' "$*" >&2; exit 1; }

gui_ok() {
    [ -z "${GTA_MAC_NO_GUI:-}" ] && [ -z "${CI:-}" ] && [ "$(uname -s)" = Darwin ] && [ -x /usr/bin/osascript ] && [ -t 1 ]
}

# osa SCRIPT-ON-STDIN args...: run an AppleScript with arguments; the answer is on stdout; failure = cancelled
osa() { /usr/bin/osascript - "$@" 2>/dev/null; }

note_dialog() {   # note_dialog "text": a message the user reads and closes
    if gui_ok; then
        osa "$1" <<'EOF' >/dev/null
on run argv
    display dialog (item 1 of argv) buttons {"OK"} default button 1 with title "GTA VI Port"
end run
EOF
    else
        say "$1"
    fi
}

ask_yes() {   # ask_yes "question": yes = 0
    [ "${GTA_MAC_YES:-}" = 1 ] && return 0
    if gui_ok; then
        local r
        r="$(osa "$1" <<'EOF'
on run argv
    button returned of (display dialog (item 1 of argv) buttons {"لا — No", "نعم — Yes"} default button 2 with title "GTA VI Port")
end run
EOF
)"
        case "$r" in *Yes*) return 0 ;; *) return 1 ;; esac
    fi
    local a
    printf '%s [y/N] ' "$1"
    read -r a || return 1
    case "$a" in y|Y|yes|YES) return 0 ;; *) return 1 ;; esac
}

pick_folder() {   # pick_folder "prompt" -> a path without a trailing slash
    local r
    if gui_ok; then
        r="$(osa "$1" <<'EOF'
on run argv
    POSIX path of (choose folder with prompt (item 1 of argv))
end run
EOF
)"
    else
        printf '%s\nfolder: ' "$1" >&2
        read -r r || r=""
    fi
    r="${r%/}"
    [ -n "$r" ] && printf '%s' "$r"
}

pick_file() {
    local r
    if gui_ok; then
        r="$(osa "$1" <<'EOF'
on run argv
    POSIX path of (choose file with prompt (item 1 of argv))
end run
EOF
)"
    else
        printf '%s\nfile: ' "$1" >&2
        read -r r || r=""
    fi
    [ -n "$r" ] && printf '%s' "$r"
}

load_conf() {
    SAVED_PACKAGE=""; SAVED_EXE=""
    [ -f "$conf" ] || return 0
    SAVED_PACKAGE="$(sed -n 's/^PACKAGE=//p' "$conf" | head -1)"
    SAVED_EXE="$(sed -n 's/^EXE=//p' "$conf" | head -1)"
}

save_conf() {   # remembers where the game folder is (a path, nothing from inside it)
    mkdir -p "$(dirname "$conf")" 2>/dev/null || return 0
    printf 'PACKAGE=%s\nEXE=%s\n' "$package" "$exe" >"$conf" 2>/dev/null || true
}

find_py() {   # a Python 3.12 or newer
    local c d p
    for c in python3.15 python3.14 python3.13 python3.12 python3; do
        for d in /opt/homebrew/bin /usr/local/bin ""; do
            if [ -z "$d" ]; then p="$(command -v "$c" 2>/dev/null)"; else p="$d/$c"; fi
            [ -n "$p" ] && [ -x "$p" ] && "$p" -c 'import sys; sys.exit(sys.version_info < (3, 12))' 2>/dev/null && { printf '%s' "$p"; return 0; }
        done
    done
    return 1
}

any_py() {   # any python3 that runs without asking to install the Xcode tools first
    local p
    p="$(find_py)" && { printf '%s' "$p"; return 0; }
    for p in /opt/homebrew/bin/python3 /usr/local/bin/python3; do [ -x "$p" ] && { printf '%s' "$p"; return 0; }; done
    xcode-select -p >/dev/null 2>&1 && [ -x /usr/bin/python3 ] && { printf '/usr/bin/python3'; return 0; }
    return 1
}

need_repo() {
    [ -f "$port/tools/setup.sh" ] && [ -f "$port/tools/ios/build_shader_corpus.py" ] ||
        die "this file must stay inside the repository checkout (tools/mac/); $port has no tools/setup.sh"
}

# mac_os_ok: 0 when this Mac runs macOS 26.4 or later, which the repository's Mac binary declares (README, CMakeLists.txt);
# 2 when the version cannot be read (not a Mac); 1 when it is older.
mac_os_ok() {
    local ver major rest minor
    ver="$(sw_vers -productVersion 2>/dev/null)" || return 2
    major="${ver%%.*}"
    rest="${ver#*.}"; [ "$rest" = "$ver" ] && rest=0
    minor="${rest%%.*}"
    case "$major$minor" in ''|*[!0-9]*) return 2 ;; esac
    [ "$major" -gt 26 ] && return 0
    [ "$major" -eq 26 ] && [ "$minor" -ge 4 ] && return 0
    return 1
}

facts() {
    local mem free chip ver
    ver="$(sw_vers -productVersion 2>/dev/null || echo unknown)"
    chip="$(sysctl -n machdep.cpu.brand_string 2>/dev/null || echo unknown)"
    mem=$(( $(sysctl -n hw.memsize 2>/dev/null || echo 0) / 1073741824 ))
    free="$(df -k "$HOME" | awk 'NR == 2 {print int($4 / 1048576)}')"
    say "  macOS $ver on $chip, $mem GB memory, $free GiB free in the home folder"
    [ "$(sysctl -n hw.optional.arm64 2>/dev/null || echo 0)" = 1 ] || say "  NOTE: this is not an Apple silicon Mac: the repository's own route (mac) needs one"
    [ "$mem" -ge 24 ] || say "  NOTE: under 24 GB of memory: the README says machines with less are not expected to work yet (tools/play.sh refuses without --force)"
    mac_os_ok
    [ $? -eq 1 ] && say "  NOTE: macOS $ver is older than 26.4, which the Mac binary declares (README): job 2 (mac) cannot start on it. Job 1 (iphone) does not depend on the macOS version."
    return 0
}

do_check() {
    need_repo
    rule "This Mac"
    facts
    local py
    py="$(any_py)" || py=""
    rule "Job 1: the shader folder for the iPhone (the folder 'apple'), on any Mac"
    if [ -n "$py" ]; then
        "$py" -I "$port/tools/ios/build_shader_corpus.py" --check
    else
        say "  MISSING  a Python 3 (install Homebrew from https://brew.sh, then: brew install python llvm spirv-tools spirv-cross)"
    fi
    rule "Job 2: play on this Mac with the repository's own route (tools/setup.sh, tools/play.sh)"
    load_conf
    local p="${GTA_MAC_PACKAGE:-$SAVED_PACKAGE}" e="${GTA_MAC_EXE:-$SAVED_EXE}"
    if [ -n "$p" ] && [ -n "$e" ]; then
        "$port/tools/setup.sh" --only preflight --package "$p" --exe "$e" 2>&1 || true
    else
        say "  (no game folder chosen yet, so the lines for the package and executable below are expected to say MISSING)"
        "$port/tools/setup.sh" --only preflight 2>&1 || true
    fi
    rule "What the README says about job 2"
    say "  - tested on one M4 Pro MacBook Pro with 24 GB, macOS 27.0.1; nothing else has run it"
    say "  - frame rate in the world: about 2 frames/s (1.8-3); runs end 1-3 minutes into the world (memory guards)"
    say "  - setup: about 16 hours and 36 GiB on that machine (40 GiB free are required)"
    say "  - the game folder must be your own copy of the Xbox Series package (version 1.0.2.1) and its executable"
}

ask_paths() {   # sets package and exe (and remembers them)
    load_conf
    package="${GTA_MAC_PACKAGE:-$SAVED_PACKAGE}"
    exe="${GTA_MAC_EXE:-$SAVED_EXE}"
    if [ -n "$package" ] && [ -n "$exe" ] && [ -f "$package/shaders.rpf" ] && [ -f "$exe" ]; then
        if [ -z "${GTA_MAC_PACKAGE:-}" ] && ! ask_yes "نستخدم نفس اللعبة؟ — Use the same game as last time?
$package"; then package=""; exe=""; fi
    else
        package=""; exe=""
    fi
    if [ -z "$package" ]; then
        package="$(pick_folder "اختر مجلد حزمة اللعبة (فيه shaders.rpf) — Choose the game package folder (the one that holds shaders.rpf)")" ||
            die "no game folder chosen"
    fi
    [ -f "$package/shaders.rpf" ] || die "$package has no shaders.rpf: choose the folder that directly holds it"
    if [ -z "$exe" ]; then
        exe="$(pick_file "اختر ملف اللعبة التنفيذي (exe) — Choose the game executable")" || die "no executable chosen"
    fi
    [ -f "$exe" ] || die "$exe is not a file"
    save_conf
}

keep_awake() {   # keep_awake COMMAND...: run it with the Mac kept awake (caffeinate ships with macOS)
    if [ -x /usr/bin/caffeinate ]; then /usr/bin/caffeinate -i "$@"; else "$@"; fi
}

do_iphone() {
    need_repo
    rule "Shader folder for the iPhone"
    local py out
    py="$(find_py)" || { do_check; die "Python 3.12 or newer is missing (brew install python llvm spirv-tools spirv-cross); see above"; }
    ask_paths
    out="${GTA_MAC_OUT:-$HOME/GTA-VI-iPhone-Shaders}"
    say "game folder : $package"
    say "executable  : $exe"
    say "result      : $out/apple"
    "$py" -I "$port/tools/ios/build_shader_corpus.py" --package "$package" --exe "$exe" --out "$out" --dry-run || {
        note_dialog "ينقص جهازك شيء قبل البدء — شاهد النافذة (Terminal). Something is missing on this Mac: see the Terminal window."
        die "not ready (above)"
    }
    ask_yes "سيبدأ البناء الآن وقد يستغرق ساعات (حوالي 3 ساعات أو أكثر). أبقِ الماك شغالاً ومشبوكاً بالكهرباء. نبدأ؟
The build can take hours (about 3 h or more). Keep the Mac awake and plugged in. Start?" || { say "stopped"; return 0; }
    keep_awake "$py" -I "$port/tools/ios/build_shader_corpus.py" --package "$package" --exe "$exe" --out "$out" --clean || die "the build stopped (above); run this again to resume"
    [ -x /usr/bin/open ] && gui_ok && /usr/bin/open "$out/apple"
    note_dialog "تم! انسخ مجلد apple كاملاً إلى داخل مجلد اللعبة الذي تستورده في تطبيق الآيفون.
Done! Copy the whole 'apple' folder into the game folder you import in the iPhone app.
$out/apple"
}

do_mac() {
    need_repo
    rule "Set up and play on this Mac (the repository's own route)"
    facts
    mac_os_ok
    if [ $? -eq 1 ] && [ "${GTA_MAC_FORCE:-}" != 1 ]; then
        note_dialog "هذا الماك أقدم من macOS 26.4 المطلوب للنسخة (حسب README). يمكنك تجهيز شيدرات الآيفون فقط.
This Mac runs macOS older than 26.4, which the Mac binary needs (README). The iPhone shader job still works. (GTA_MAC_FORCE=1 overrides.)"
        die "macOS is older than 26.4; stopping (GTA_MAC_FORCE=1 to try anyway)"
    fi
    ask_paths
    say "game folder : $package"
    say "executable  : $exe"
    "$port/tools/setup.sh" --only preflight --package "$package" --exe "$exe" || {
        note_dialog "ينقص جهازك شيء — شاهد النافذة (Terminal). Something is missing on this Mac: see the Terminal window."
        die "preflight failed (above): install what is listed with MISSING, then run this again"
    }
    "$port/tools/setup.sh" --dry-run --package "$package" --exe "$exe" | sed -n '1,60p'
    ask_yes "الإعداد حوالي 16 ساعة و36 جيجابايت حسب README، واللعبة تشتغل بحوالي 2 فريم/ثانية فقط وتنتهي بعد 1-3 دقائق. نكمل؟
Setup is about 16 hours and 36 GiB per the README; the game then runs at about 2 frames/s and a run ends after 1-3 minutes. Continue?" ||
        { say "stopped"; return 0; }
    keep_awake "$port/tools/setup.sh" --package "$package" --exe "$exe" || die "setup stopped (above); run this again to resume (finished stages are skipped)"
    "$port/tools/play.sh"
}

do_play() {
    need_repo
    "$port/tools/play.sh"
}

do_menu() {
    local pick="${1:-}"
    if [ -z "$pick" ]; then
        if gui_ok; then
            pick="$(osa <<'EOF'
choose from list {"1) فحص هذا الماك — Check this Mac", "2) شيدرات الآيفون — Build the shader folder for the iPhone", "3) تشغيل اللعبة على هذا الماك — Set up and play on this Mac", "4) تشغيل فقط (بعد الإعداد) — Play"} with prompt "GTA VI Port" default items {"1) فحص هذا الماك — Check this Mac"}
EOF
)"
        else
            say "1) check   2) iphone (shader folder)   3) mac (set up and play)   4) play"
            printf 'choose 1-4: '
            read -r pick || pick=""
        fi
    fi
    case "$pick" in
        1*|check) do_check ;;
        2*|iphone) do_iphone ;;
        3*|mac) do_mac ;;
        4*|play) do_play ;;
        *) say "nothing chosen" ;;
    esac
}

mode="${1:-menu}"
case "$mode" in
    menu) do_menu ;;
    check|iphone|mac|play) do_menu "$mode" ;;
    -h|--help) sed -n '2,20p' "$0" | sed 's/^# \{0,1\}//' ;;
    *) die "unknown mode $mode (menu, check, iphone, mac, play)" ;;
esac
status=$?
# Finder opens a .command in a Terminal window that closes with it; keep the text readable
if [ -t 0 ] && [ -z "${CI:-}" ] && [ "$mode" = menu ]; then
    printf '\nPress Return to close this window. '
    read -r _ || true
fi
exit "$status"
