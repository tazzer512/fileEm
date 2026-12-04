# 7z test files

Made by 7-Zip, from libarchive's test suite (`libarchive/test/test_read_format_7zip_*.7z.uu` of libarchive v3.8.11,
decoded; BSD 2-clause, Copyright Tim Kientzle and the libarchive contributors). Most 7z tests write their archives
themselves through libarchive's 7z writer; these cover what that writer can't make.

| File | libarchive's file | Holds |
| --- | --- | --- |
| `lzma2.7z` | `test_read_format_7zip_lzma2.7z` | LZMA2: `file1` (2844 bytes, libarchive's COPYING text) |
| `arm64-lzma2.7z` | `test_read_format_7zip_lzma2_arm64.7z` | the ARM64 filter + LZMA2: `hw-arm64` (70368 bytes, an ARM64 program) |
| `deflate.7z` | `test_read_format_7zip_deflate.7z` | Deflate: the same `file1` |
| `bzip2.7z` | `test_read_format_7zip_bzip2.7z` | BZip2: the same `file1` |
| `encrypted.7z` | `test_read_format_7zip_encryption.7z` | 7zAES: `bar.txt` (data encrypted) |
| `encrypted-header.7z` | `test_read_format_7zip_encryption_header.7z` | 7zAES with the file list encrypted too |

`names.7z` is fileEm's own, made with 7-Zip 23.01 (`7z a -t7z -mx=9`): a folder `Zomer ☀️` with `naïve.txt`
("naïve\n") and `日本語.txt` ("nihongo\n"), names that aren't ASCII.

The tests check contents by size and FNV-1a 64 hash, taken from `7z x` of these files.
