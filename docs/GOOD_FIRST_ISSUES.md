# Good first issues

## 1. Hard links counted once

Files with several hard links are counted once per link. Track (device, inode) on Unix and the file index on Windows to count each file once, behind `--dedupe-hardlinks`.

## 2. Disk usage instead of apparent size

Add `--disk-usage` to report allocated blocks (`st_blocks * 512` on Unix, compressed/sparse size on Windows).

## 3. Stay on one filesystem

Implement `Options::one_filesystem` (`-X`): do not cross into other mounted filesystems.

## 4. Sort by file count

Add `--sort files` to find folders with huge numbers of small files (caches, node_modules).

## 5. Progress line

On large drives, print a live "scanned N folders..." line to stderr while scanning, cleared at the end.

## 6. Homebrew and Scoop packages

Add a Homebrew formula and a Scoop manifest that download the release binaries.