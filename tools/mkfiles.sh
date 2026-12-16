#!/bin/sh
# Synthetic folders for file system benchmarks (the twin of tools/mkfiles.ps1).
#
#   tools/mkfiles.sh                    100,000 files in $TMPDIR/iw-fs-bench/files-100000, and a tree
#   tools/mkfiles.sh 20000 /data/bench
#   tools/mkfiles.sh clean [dir]        removes everything under dir
#
# The flat folder gets COUNT files with varied names (words in several scripts, numbers, spaces,
# several dots), extensions and sizes: most are small and written for real; one in six gets a size
# up to 64 MB as a sparse file. A few are hidden (a leading dot) or read-only. The tree (4 levels,
# 5 folders per level, 5 files in each folder) is for copy, move and delete runs. Everything is
# made under the folder given (default $TMPDIR/iw-fs-bench, else /tmp/iw-fs-bench); a folder
# already made with the same count is reused. The last line printed is the folder to benchmark:
#
#   IW_FS_BENCH_DIR=$(tools/mkfiles.sh | tail -n 1) build/release/tests -v fs_bench
set -eu

if [ "${1:-}" = clean ]; then
  dir=${2:-${TMPDIR:-/tmp}/iw-fs-bench}
  if [ -d "$dir" ]; then
    chmod -R u+w "$dir"
    rm -rf "$dir"
    echo "removed $dir"
  fi
  exit 0
fi

count=${1:-100000}
dir=${2:-${TMPDIR:-/tmp}/iw-fs-bench}
dir=${dir%/}
mkdir -p "$dir"
command -v perl >/dev/null 2>&1 || { echo "error: perl not found" >&2; exit 1; }

# Perl does the work: no process per file. Names are characters until a system call needs bytes.
COUNT=$count DIR=$dir perl -e '
use strict;
use warnings;
use Time::HiRes qw(time);

my @words = ("report", "photo", "invoice", "notes", "draft", "IMG", "DSC", "backup", "project", "data", "meeting",
             "budget", "r\x{e9}sum\x{e9}", "na\x{ef}ve caf\x{e9}", "\x{65e5}\x{672c}\x{8a9e}",
             "\x{41f}\x{440}\x{438}\x{432}\x{435}\x{442}", "\x{3b5}\x{3bb}\x{3bb}\x{3b7}\x{3bd}\x{3b9}\x{3ba}\x{3ac}",
             "final", "copy of", "Screenshot", "readme", "build", "test", "chapter", "track", "scan", "letter",
             "slides", "\x{1F600} smile", "Q3 numbers");
my @exts = ("txt", "jpg", "png", "pdf", "docx", "xlsx", "pptx", "mp3", "mp4", "zip", "cpp", "h", "json", "md", "log",
            "csv", "html", "exe", "dll", "psd", "mov", "", "tar.gz", "7z", "JPG", "heic");

# A small linear congruential generator: the same names on every run.
my $state = 12345;
sub below { my ($n) = @_; $state = ($state * 1103515245 + 12345) % 2147483648; return int($state / 2147483648 * $n); }

sub bytes { my ($s) = @_; my $b = $s; utf8::encode($b); return $b; }

sub name {
  my ($i) = @_;
  my $w = $words[below(scalar @words)];
  my $k = below(5);
  my $stem = $k == 0 ? "$w $i" : $k == 1 ? sprintf("%s_%06d", $w, $i) : $k == 2 ? sprintf("%05d - %s", $i, $w)
           : $k == 3 ? "$w.$i.v" . (1 + below(9)) : "$w$i";
  my $ext = $exts[below(scalar @exts)];
  my $hidden = below(1000) < 5 ? "." : "";
  return $hidden . ($ext eq "" ? $stem : "$stem.$ext");
}

sub size {
  my $k = below(6);
  return 0 if $k == 0;
  return below(4096) if $k < 5;
  return 4096 + below(64) * below(1 << 20);
}

my $data = join("", map { chr(97 + $_ % 26) } 0 .. 4095);

sub make {
  my ($path, $size) = @_;
  my $p = bytes($path);
  open(my $f, ">", $p) or die "cannot create $p: $!";
  print $f substr($data, 0, $size) if $size <= 4096;
  close($f);
  truncate($p, $size) if $size > 4096;  # sparse
  chmod(0444, $p) if below(1000) < 3;
}

sub entries {
  my ($d) = @_;
  opendir(my $h, $d) or return -1;
  my $n = grep { $_ ne "." && $_ ne ".." } readdir($h);
  closedir($h);
  return $n;
}

my ($count, $dir) = ($ENV{COUNT}, $ENV{DIR});
utf8::decode($dir);
my $flat = "$dir/files-$count";
if (entries(bytes($flat)) == $count) {
  print bytes("reusing $flat ($count files)\n");
} else {
  system("chmod", "-R", "u+w", bytes($flat)) if -d bytes($flat);
  system("rm", "-rf", bytes($flat)) if -d bytes($flat);
  mkdir(bytes($flat)) or die "cannot create $flat: $!";
  my $t0 = time;
  my $total = 0;
  for my $i (0 .. $count - 1) {
    my $size = size();
    make("$flat/" . name($i), $size);
    $total += $size;
  }
  print bytes(sprintf("made %d files (%.1f GB as listed, sparse beyond 4 KB) in %.1f s: %s\n", $count, $total / 2**30,
                      time - $t0, $flat));
}

my $tree = "$dir/tree-4-5";
if (!-d bytes($tree)) {
  my $t0 = time;
  my $made = 0;
  my $level;
  $level = sub {
    my ($d, $depth) = @_;
    for (1 .. 5) { make("$d/" . name($made++), size() % 65536); }
    return if $depth == 0;
    for my $i (0 .. 4) {
      my $sub = "$d/" . $words[below(scalar @words)] . " folder $i";
      mkdir(bytes($sub)) or die "cannot create $sub: $!";
      $level->($sub, $depth - 1);
    }
  };
  mkdir(bytes($tree)) or die "cannot create $tree: $!";
  $level->($tree, 4);
  print bytes(sprintf("made a tree of %d files in %.1f s: %s\n", $made, time - $t0, $tree));
} else {
  print bytes("reusing $tree\n");
}
print bytes("$flat\n");
'
