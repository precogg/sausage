#!/bin/sh
# Installs a release of the Sausage engine: its command goes to ~/.sausage/bin/sausage, and the engine beside it.
#
#   sh install.sh [--version 0.0.1] [--root DIR] [--no-default] [--modify-path]
#   sh install.sh --archive sausage-0.0.1-linux-x86_64.tar.gz --checksums SHA256SUMS.txt
#
# It writes only below the root, and with --modify-path one line into your shell's own file. Nothing is unpacked before its SHA-256 is
# what both the engine's site and its repository say, and each name in the archive has been looked at. `sausage toolchain install`
# does the same (packages/cli/src/install.blood, archive.blood, release.blood), and both use the same folders as locks, so the two may
# run at once. See docs/decisions/0104-releases-versioning-and-installation.md.
#
# All of it is in functions, and the last line starts it: half a download does nothing.
set -eu
umask 022
LC_ALL=C
export LC_ALL

MOST_FILES=20000
MOST_BYTES=536870912
MOST_TEXT=1048576

# What has to be put away at the end, however it comes.
scratch=
held=
half=

say() { printf '%s\n' "$*"; }
die() { printf 'sausage-install: %s\n' "$*" >&2; exit 1; }

usage() {
  cat <<'END'
usage: sh install.sh [options]
  --version VERSION   that release, such as 0.0.1; the latest without it
  --root DIR          where releases go; SAUSAGE_DIR, or ~/.sausage without it. Also --dir
  --no-default        leave the release that `sausage` starts as it is
  --modify-path       write the folder of `sausage` into the file that your shell reads
  --archive FILE      install this archive, and ask no network. It needs --checksums too
  --checksums FILE    the SHA256SUMS.txt that came with it
  -h, --help          this text
END
}

put_away() {
  status=$?
  trap - EXIT
  for lock in $held; do rm -rf "${toolchains:?}/${lock:?}"; done
  if [ -n "$half" ]; then rm -f "${half:?}"; fi
  if [ -n "$scratch" ]; then rm -rf "${scratch:?}"; fi
  exit "$status"
}

is_version() { printf '%s\n' "$1" | grep -Eq '^(0|[1-9][0-9]{0,8})\.(0|[1-9][0-9]{0,8})\.(0|[1-9][0-9]{0,8})$'; }
is_sha() { printf '%s\n' "$1" | grep -Eq '^[0-9a-f]{64}$'; }

# Whether version $1 is before $2.
is_before() {
  awk -v a="$1" -v b="$2" 'BEGIN { split(a, x, "."); split(b, y, "."); for (i = 1; i <= 3; i++) if (x[i] + 0 != y[i] + 0) exit !(x[i] + 0 < y[i] + 0); exit 1 }'
}

target_name() {
  case "$(uname -s)" in
    Linux) os=linux ;;
    Darwin) os=macos ;;
    *) die "there is no release for $(uname -s). On Windows, use install.ps1" ;;
  esac
  case "$(uname -m)" in
    x86_64 | amd64) cpu=x86_64 ;;
    aarch64 | arm64) cpu=arm64 ;;
    *) die "there is no release for this processor: $(uname -m)" ;;
  esac
  # A shell under Rosetta says x86_64 on a Mac that has the other one.
  if [ "$os" = macos ] && [ "$(sysctl -n sysctl.proc_translated 2>/dev/null || :)" = 1 ]; then cpu=arm64; fi
  printf '%s-%s\n' "$os" "$cpu"
}

# ---- what the makers say ----

# Prints each value in the JSON of file $1 with its place in front, as `/targets/linux-x86_64/size<TAB>123`. A name that is there
# twice is an error, as two programs could read two things in it.
flat() {
  awk '
    function bad(why) { print "this is no JSON: " why > "/dev/stderr"; failed = 1; exit 1 }
    function space() { while (p <= n && index(" \t\r\n", substr(s, p, 1))) p++ }
    function text(   out, c) {
      if (substr(s, p, 1) != "\"") bad("a name is missing")
      p++; out = ""
      while (1) {
        if (p > n) bad("it ends in a text")
        c = substr(s, p++, 1)
        if (c == "\"") return out
        if (c == "\\") {
          c = substr(s, p++, 1)
          if (c == "u") { p += 4; c = "?" } else if (!index("\"\\/", c)) c = "?"
        }
        if (c == "\t" || c == "\n") c = "?"
        out = out c
      }
    }
    function value(at,   c, name, i, word, parts) {
      if (at in seen) bad(at " is there twice")
      seen[at] = 1
      if (split(at, parts, "/") > 40) bad("it is too deep")
      space(); c = substr(s, p, 1)
      if (c == "{" || c == "[") {
        p++; space()
        if (substr(s, p, 1) == (c == "{" ? "}" : "]")) { p++; return }
        for (i = 0; ; i++) {
          space()
          if (c == "{") {
            name = text(); gsub("/", "?", name); space()
            if (substr(s, p++, 1) != ":") bad("a colon is missing")
          } else name = i
          value(at "/" name); space()
          word = substr(s, p++, 1)
          if (word == (c == "{" ? "}" : "]")) return
          if (word != ",") bad("a comma is missing")
        }
      }
      if (c == "\"") word = text()
      else {
        word = ""
        while (p <= n && index("+-.0123456789abcdefghijklmnopqrstuvwxyzE", substr(s, p, 1))) word = word substr(s, p++, 1)
        if (word == "") bad("a value is missing")
      }
      print at "\t" word
    }
    { s = s $0 "\n" }
    END { if (failed) exit 1; n = length(s); p = 1; value(""); space(); if (p <= n) bad("something follows it") }
  ' "$1"
}
# The value at place $2 of the flat file $1.
of() { awk -F '\t' -v at="$2" '$1 == at { print $2 }' "$1"; }

# Gets $1 as file $2, of at most $3 bytes.
fetch() {
  # An old curl does not keep to --max-filesize where the server does not say how much comes. The limit counts in blocks of 512
  # bytes, or in some shells of 1024.
  code=$(ulimit -f $(($3 / 512 + 1)) 2>/dev/null; curl -q --globoff --proto =https --proto-redir =https --tlsv1.2 -L --max-redirs 5 --connect-timeout 15 --max-time 600 \
    --retry 3 --retry-delay 2 -sS --max-filesize "$3" -A "sausage-install ($target)" -o "$2" -w '%{http_code}' --url "$1") || die "cannot get $1"
  [ "$code" = 200 ] || die "cannot get $1: the server answers $code"
  if [ ! -f "$2" ] || [ "$(wc -c <"$2")" -gt "$3" ]; then die "more comes from $1 than should"; fi
}

# Checks what a file about releases, from $1 and flat in $2, says of itself.
check_release() {
  [ "$(of "$2" /schema_version)" = 1 ] || die "$1 is in another format than this installer reads. Get the present one"
  of "$2" /sequence | grep -Eq '^[1-9][0-9]{0,17}$' || die "$1 has no number"
  is_version "$(of "$2" /version)" || die "$1 names no version"
  [ "$(of "$2" /tag)" = "v$(of "$2" /version)" ] || die "$1 has the tag of another version"
}

sha_of() {
  if command -v sha256sum >/dev/null 2>&1; then sha256sum <"$1"; else shasum -a 256 <"$1"; fi | awk '{ print $1 }'
}

# What SHA256SUMS.txt $1 says of file $2. Every line in it has to be right.
sum_of() {
  awk -v file="$2" '
    $0 == "" { next }
    length($0) < 67 || substr($0, 1, 64) !~ /^[0-9a-f]+$/ || substr($0, 65, 2) !~ /^ [ *]$/ || substr($0, 67) !~ /^[-+._0-9A-Za-z]+$/ || (substr($0, 67) in seen) { wrong = 1; exit }
    { seen[substr($0, 67)] = substr($0, 1, 64) }
    END { if (wrong || !(file in seen)) exit 1; print seen[file] }
  ' "$1"
}

# ---- the archive ----

# Reads the names in the archive $1, and then a line about each, and prints how many files there are.
check_archive() {
  tar -tzf "$1" >"$scratch/names" || die "the archive cannot be read"
  tar -tvzf "$1" >"$scratch/lines" || die "the archive cannot be read"
  awk -v most_files="$MOST_FILES" -v most_bytes="$MOST_BYTES" '
    function bad(why) { print "sausage-install: the archive is refused: " why > "/dev/stderr"; failed = 1; exit 1 }
    function portable(name,   parts, k, i, stem) {
      if (name == "" || name !~ /^[ -~]+$/ || name ~ /[\\:*?"<>|]/) return 0
      k = split(name, parts, "/")
      for (i = 1; i <= k; i++) {
        if (parts[i] == "" || parts[i] ~ /[. ]$/) return 0
        stem = tolower(parts[i]); sub(/\..*/, "", stem); gsub(/^ +| +$/, "", stem)
        if (stem ~ /^(con|prn|aux|nul|com[1-9]|lpt[1-9])$/) return 0
      }
      return 1
    }
    FILENAME == ARGV[1] { given[++count] = $0; next }
    {
      name = given[++line]
      if (line > count) bad("its two lists do not agree")
      if (line > most_files) bad("it has more than " most_files " files")
      if (length(name) > 400) bad("a name is too long")
      mode = $1
      folder = substr(mode, 1, 1) == "d"
      if (!folder && substr(mode, 1, 1) != "-") bad("it has something that is no file and no folder: " $0)
      if (length(mode) < 10 || mode ~ /[sStT]/) bad("a file has rights that it may not have: " $0)
      if (length($0) <= length(name) || substr($0, length($0) - length(name)) != " " name) bad("its two lists do not agree")
      about = substr($0, 1, length($0) - length(name))
      if (folder) sub(/\/$/, "", name)
      if (!portable(name)) bad("a name is not allowed: " name)
      if (!folder) {
        # GNU: mode owner size 2026-12-26 20:00. BSD: mode links owner group size Dec 26 20:00. An owner may have spaces.
        k = split(about, words, " ")
        size = words[k - 1] ~ /^[0-9]+-[0-9]+-[0-9]+$/ ? words[k - 2] : words[k - 3]
        if (size !~ /^[0-9]+$/) bad("a line about it cannot be read: " $0)
        files++; bytes += size
        if (bytes > most_bytes) bad("it unpacks to more than " most_bytes " bytes")
      }
      k = split(name, parts, "/"); path = ""
      for (i = 1; i <= k; i++) {
        path = path (i > 1 ? "/" : "") parts[i]; key = tolower(path); whole = i == k; is_file = whole && !folder
        if (key in place && (place[key] != path || kind[key] == "file" || is_file || (whole && kind[key] == "listed"))) bad("two names are for one place: " name)
        place[key] = path
        if (whole) kind[key] = is_file ? "file" : "listed"
      }
    }
    END { if (failed) exit 1; if (!count || line != count) bad("its two lists do not agree"); print files + 0 }
  ' "$scratch/names" "$scratch/lines"
}

# Unpacks the archive $1 into $scratch/tree, and looks at what came out.
unpack() {
  files=$(check_archive "$1") || exit 1
  tree=$scratch/tree
  mkdir -m 700 "$tree"
  tar -xzf "$1" -C "$tree" --no-same-owner --no-same-permissions || die "the archive cannot be unpacked"
  [ -z "$(find "$tree" ! -type f ! -type d)" ] || die "something was unpacked that is no file and no folder"
  [ "$(find "$tree" -type f | wc -l)" -eq "$files" ] || die "what was unpacked is not what the archive lists"
  [ "$(cat "$tree/.sausage-version" 2>/dev/null || :)" = "$version" ] || die "the archive is not of Sausage $version"
  [ -x "$tree/sausage" ] || die "there is no program in the archive"
  # In a folder of a game it would hand over to the release that the game wants.
  told=$(cd "$tree" && SAUSAGE_TOOLCHAIN=local ./sausage --version 2>&1) || die "this system does not run the engine: $told
On Linux it needs glibc 2.31 or later, which Debian 11 and Ubuntu 20.04 have. Alpine has none"
  chmod 755 "$tree"
}

# ---- the folders that both installers use ----

runs() { [ -d "/proc/$1" ] || kill -0 "$1" 2>/dev/null || ps -p "$1" >/dev/null 2>&1; }

# Takes the lock $1 of $toolchains, which is a folder with the number of its process in it.
take_lock() {
  lock=$toolchains/$1
  waited=0
  nobody=0
  until mkdir -m 700 "$lock" 2>/dev/null; do
    [ -d "$lock" ] || [ "$waited" -lt 5 ] || die "cannot make $lock"
    owner=$(cat "$lock/pid" 2>/dev/null || :)
    case $owner in '' | *[!0-9]*) nobody=$((nobody + 1)) ;; *) nobody=0 ;; esac
    if [ "$nobody" -gt 10 ] || { [ "$nobody" = 0 ] && ! runs "$owner"; }; then
      # Whoever had it is gone. If another took it just now, it goes back.
      gone=$toolchains/.left-$$
      if mv "$lock" "$gone" 2>/dev/null; then
        if [ "$(cat "$gone/pid" 2>/dev/null || :)" = "$owner" ] || [ -e "$lock" ]; then rm -rf "${gone:?}"; else mv "$gone" "$lock"; fi
      fi
      nobody=0
      continue
    fi
    [ "$waited" -lt 60 ] || die "another command changes the installed releases: process ${owner:-unknown}. Try again when it ended, or delete $lock"
    waited=$((waited + 1))
    sleep 1
  done
  held="$1 $held"
  say $$ >"$lock/pid"
}
free_lock() {
  rm -rf "${toolchains:?}/${1:?}"
  held=$(for lock in $held; do [ "$lock" = "$1" ] || printf '%s ' "$lock"; done)
}

has() { [ "$(cat "$toolchains/v$1/.sausage-version" 2>/dev/null || :)" = "$1" ] && [ -f "$toolchains/v$1/sausage" ]; }

# Brings back a release whose replacement did not come, and clears away what commands that were cut off left. Under its lock.
mend() {
  for old in "$toolchains/.trash-$version-"*; do
    if [ -d "$old" ] && [ ! -e "$home" ] && [ "$(cat "$old/.sausage-version" 2>/dev/null || :)" = "$version" ]; then mv "$old" "$home"; fi
    if [ -d "$old" ] && [ -e "$home" ]; then rm -rf "${old:?}"; fi
  done
  for old in "$toolchains/.removed-$version-"*; do [ ! -d "$old" ] || rm -rf "${old:?}"; done
  for old in "$toolchains/.staging-$version-"* "$toolchains/.staging-latest-"*; do
    [ ! -d "$old" ] || runs "${old##*-}" || rm -rf "${old:?}"
  done
}

# Whether the release is there now. If not, the folder $1 becomes it, when there is one.
is_there() {
  take_lock ".install-$version.lock.d"
  mend
  there=no
  if has "$version"; then there=yes
  elif [ -e "$home" ]; then die "$home is there and is no whole release. Delete it, or run \`sausage toolchain install $version --force\`"; fi
  [ "$there" = yes ] || [ -z "${1:-}" ] || mv "$1" "$home"
  free_lock ".install-$version.lock.d"
}

default_version() { basename "$(readlink "$root/default" 2>/dev/null || :)" | sed -n 's/^v//p'; }

set_default() {
  take_lock ../.default.lock.d
  now=$(default_version)
  if [ -n "$now" ] && has "$now" && is_before "$version" "$now"; then
    say "\`sausage\` stays at $now, which is newer. \`sausage toolchain default $version\` changes that"
  else
    [ -L "$root/default" ] || [ ! -e "$root/default" ] || die "$root/default is no link. Move it away"
    half=$root/.default.$$
    rm -f "${half:?}"
    ln -s "toolchains/v$version" "$half"
    # In one step, where `mv` has a word for that: GNU, BSD, any other.
    mv -fT "$half" "$root/default" 2>/dev/null || mv -fh "$half" "$root/default" 2>/dev/null || { rm -f "${root:?}/default" && mv "$half" "$root/default"; }
    half=
  fi
  mkdir -p "$root/bin"
  if [ ! -e "$root/bin/sausage" ] && [ ! -L "$root/bin/sausage" ]; then ln -s ../default/sausage "$root/bin/sausage"; fi
  free_lock ../.default.lock.d
  [ "$(readlink "$root/bin/sausage" 2>/dev/null || :)" = ../default/sausage ] || say "$root/bin/sausage is something else, and was left alone"
}

# A text in single quotes, for a shell.
quoted() { printf "'%s'" "$(printf '%s' "$1" | sed "s/'/'\\\\''/g")"; }

tell_path() {
  case ":$PATH:" in *":$root/bin:"*) return ;; esac
  # $PATH is for the shell that reads the line.
  line="export PATH=$(quoted "$root/bin"):\"\$PATH\""
  if [ "$modify_path" = no ]; then
    say "Put this into the file that your shell reads, or run this again with --modify-path:"
    say "  $line"
    return
  fi
  case "${SHELL:-}" in
    */zsh) file=${ZDOTDIR:-$HOME}/.zshrc ;;
    */bash) if [ "${target%%-*}" = macos ]; then file=$HOME/.bash_profile; else file=$HOME/.bashrc; fi ;;
    */fish) file=${XDG_CONFIG_HOME:-$HOME/.config}/fish/conf.d/sausage.fish; line="set -gx PATH $(quoted "$root/bin") \$PATH" ;;
    *) file=$HOME/.profile ;;
  esac
  if [ -f "$file" ] && grep -Fqx "$line" "$file"; then say "$file has it already. Open a new terminal"; return; fi
  mkdir -p "$(dirname "$file")"
  printf '\n# The Sausage engine\n%s\n' "$line" >>"$file" || die "cannot write $file. The release itself is installed"
  say "Wrote it into $file. Open a new terminal, or run:"
  say "  $line"
}

# ---- where it comes from ----

sources() {
  policy=${SAUSAGE_RELEASE_URL:-https://sausage-engine.org/release/stable.json}
  printf '%s\n' "$policy" | grep -Eq '^https://[^/?#@"\\[:space:]]+/([^?#@"\\[:space:]]+)?\.json$' || die "SAUSAGE_RELEASE_URL is no https address of a stable.json: $policy"
  base=${policy%/*}
  repo=${SAUSAGE_TOOLCHAIN_REPO:-}
  if [ -z "$repo" ] && [ -z "${SAUSAGE_RELEASE_URL:-}" ]; then repo=precogg/sausage; fi
  if [ -n "$repo" ]; then
    printf '%s\n' "$repo" | grep -Eq '^[0-9A-Za-z_][-._0-9A-Za-z]{0,99}/[0-9A-Za-z_][-._0-9A-Za-z]{0,99}$' || die "SAUSAGE_TOOLCHAIN_REPO is no owner/repo: $repo"
    from=https://github.com/$repo/releases/download
    name=$repo
  else
    from=$base
    name=$base
  fi
}

# Reads what the makers say now: the latest release, those that were taken back, and that it is no older list than one seen before.
read_policy() {
  fetch "$policy" "$scratch/stable.json" "$MOST_TEXT"
  flat "$scratch/stable.json" >"$scratch/stable" || die "$policy cannot be read"
  check_release "$policy" "$scratch/stable"
  case "${XDG_CACHE_HOME:-}" in /*) cache=$XDG_CACHE_HOME/sausage ;; *) cache=${HOME:-}/.cache/sausage ;; esac
  if [ -f "$cache/releases.json" ]; then
    flat "$cache/releases.json" >"$scratch/known" || die "$cache/releases.json is damaged. Delete it, and run this again"
    at=$(awk -F '\t' -v url="$policy" '$1 ~ /^\/known\/[0-9]+\/url$/ && $2 == url { sub(/url$/, "sequence", $1); print $1 }' "$scratch/known")
    last=$([ -z "$at" ] || of "$scratch/known" "$at")
    [ "$(of "$scratch/stable" /sequence)" -ge "${last:-0}" ] || die "$policy is older than what this machine has seen. Try again later"
  fi
  [ -n "$version" ] || version=$(of "$scratch/stable" /version)
  if awk -F '\t' -v v="$version" '$1 ~ /^\/revoked_versions\/[0-9]+$/ && $2 == v { found = 1 } END { exit !found }' "$scratch/stable"; then
    die "Sausage $version was taken back by its makers. Install another one"
  fi
}

# Gets the archive of $version as $scratch/archive, and compares it with what both sides say of it.
download() {
  if [ -z "$asked" ]; then
    about=$policy
    cp "$scratch/stable" "$scratch/release"
  else
    about=$base/versions/v$version.json
    fetch "$about" "$scratch/version.json" "$MOST_TEXT"
    flat "$scratch/version.json" >"$scratch/release" || die "$about cannot be read"
    check_release "$about" "$scratch/release"
    [ "$(of "$scratch/release" /version)" = "$version" ] || die "$about is about another release"
  fi
  file=sausage-$version-$target.tar.gz
  size=$(of "$scratch/release" "/targets/$target/size")
  sum=$(of "$scratch/release" "/targets/$target/sha256")
  [ -n "$size$sum" ] || die "there is no Sausage $version for this system, which is $target"
  [ "$(of "$scratch/release" "/targets/$target/file")" = "$file" ] || die "$about gives the archive another name than it should have"
  is_sha "$sum" || die "$about has no SHA-256 of the archive"
  printf '%s\n' "$size" | grep -Eq '^[1-9][0-9]{0,8}$' || die "$about gives the archive a size that cannot be"
  [ "$size" -le "$MOST_BYTES" ] || die "$about gives the archive a size that cannot be"
  fetch "$from/v$version/SHA256SUMS.txt" "$scratch/sums" "$MOST_TEXT"
  other=$(sum_of "$scratch/sums" "$file") || die "$from/v$version/SHA256SUMS.txt cannot be read, or does not have $file"
  [ "$sum" = "$other" ] || die "$about and $from/v$version/SHA256SUMS.txt do not say the same of the archive. Do not install it, and tell the makers of the engine"
  say "Downloading $file ($(((size + 999999) / 1000000)) MB) from $name"
  fetch "$from/v$version/$file" "$scratch/archive" "$size"
  [ "$(wc -c <"$scratch/archive")" -eq "$size" ] || die "the archive has another size than it should"
  [ "$(sha_of "$scratch/archive")" = "$sum" ] || die "the archive is not the one that was published. Do not install it, and tell the makers of the engine"
}

# The same for an archive that is here already.
take_local() {
  [ -f "$archive" ] || die "there is no file $archive"
  [ -f "$checksums" ] || die "there is no file $checksums"
  file=$(basename "$archive")
  [ "$(wc -c <"$archive")" -le "$MOST_BYTES" ] || die "$archive is too large to be a release"
  cp "$archive" "$scratch/archive"
  sum=$(sum_of "$checksums" "$file") || die "$checksums cannot be read, or does not have $file"
  [ "$(sha_of "$scratch/archive")" = "$sum" ] || die "$archive is not the archive that $checksums tells of"
  name="a file"
}

main() {
  version='' root=${SAUSAGE_DIR:-} set_it=yes modify_path=no archive='' checksums=''
  while [ $# -gt 0 ]; do
    case $1 in
      --version | --root | --dir | --archive | --checksums)
        if [ $# -lt 2 ] || [ -z "$2" ]; then die "$1 needs a value. See --help"; fi
        case $1 in --version) version=${2#v} ;; --root | --dir) root=$2 ;; --archive) archive=$2 ;; --checksums) checksums=$2 ;; esac
        shift
        ;;
      --no-default) set_it=no ;;
      --modify-path) modify_path=yes ;;
      -h | --help) usage; exit 0 ;;
      *) usage >&2; die "there is no option $1" ;;
    esac
    shift
  done
  [ -z "$version" ] || is_version "$version" || die "this is no version: $version. Write three numbers, as 0.0.1"
  [ -n "$root" ] || { [ -n "${HOME:-}" ] || die "HOME is not set. Pass --root DIR"; root=$HOME/.sausage; }
  case $root in /*) ;; *) root=$(pwd)/$root ;; esac
  for tool in awk sed grep find tar readlink; do command -v "$tool" >/dev/null 2>&1 || die "this needs $tool"; done
  command -v sha256sum >/dev/null 2>&1 || command -v shasum >/dev/null 2>&1 || die "this needs sha256sum or shasum"
  target=$(target_name) || exit 1
  asked=$version
  if [ -n "$archive$checksums" ]; then
    if [ -z "$archive" ] || [ -z "$checksums" ]; then die "--archive and --checksums go together"; fi
    named=$(basename "$archive" | sed -n "s/^sausage-\\(.*\\)-$target\\.tar\\.gz\$/\\1/p")
    is_version "$named" || die "$archive is no archive for this system: it should be named sausage-<version>-$target.tar.gz"
    [ -z "$version" ] || [ "$version" = "$named" ] || die "$archive is of $named, and not of $version"
    version=$named
  else
    [ "${SAUSAGE_OFFLINE:-}" != 1 ] || die "this needs the network, and SAUSAGE_OFFLINE is 1. Pass --archive and --checksums"
    command -v curl >/dev/null 2>&1 || die "this needs curl"
    sources
  fi

  toolchains=$root/toolchains
  mkdir -p "$toolchains" || die "cannot make $toolchains"
  trap put_away EXIT
  trap 'exit 129' HUP
  trap 'exit 130' INT
  trap 'exit 143' TERM
  # Which version it will be may not be known yet.
  scratch=$toolchains/.staging-${version:-latest}-$$
  rm -rf "${scratch:?}"
  mkdir -m 700 "$scratch" || die "cannot make $scratch"
  [ -n "$archive" ] || read_policy
  home=$toolchains/v$version
  is_there
  if [ "$there" = no ]; then
    if [ -n "$archive" ]; then take_local; else download; fi
    unpack "$scratch/archive"
    (umask 077 && say "$sum" >"$tree/.archive-sha256" && say "$name" >"$tree/.source-repo")
    is_there "$tree"
    say "Installed Sausage $version in $home"
  else
    say "Sausage $version is there already, in $home"
  fi
  if [ "$set_it" = yes ]; then set_default; fi
  if [ -e "$root/bin/sausage" ]; then tell_path; else say "Nothing is in $root/bin yet: \`$home/sausage toolchain default $version\` puts \`sausage\` there"; fi
  say "\`sausage doctor\` says what else this machine needs, and \`sausage new my_game\` starts a game."
}

main "$@"
