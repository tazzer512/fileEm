# RAR test files

RAR archives can only be written by WinRAR / `rar`, so the extraction tests use files from libarchive's own test
suite (`libarchive/test/*.rar.uu` of libarchive v3.8.11, decoded; BSD 2-clause, Copyright Tim Kientzle and the
libarchive contributors). Most 7z test archives are written by the tests themselves through libarchive (the rest
are in `../7z`).

| File | libarchive's file | Holds |
| --- | --- | --- |
| `rar4.rar` | `test_read_format_rar.rar` | RAR 4: `test.txt`, `testdir/test.txt` (both "test text document\r\n"), `testemptydir/`, and the symbolic link `testlink` -> `test.txt` |
| `rar5.rar` | `test_read_format_rar5_compressed.rar` | RAR 5, compressed: `test.bin` (1200 bytes) |
| `rar5-solid.rar` | `test_read_format_rar5_multiple_files_solid.rar` | RAR 5, solid: `test1.bin` ... `test4.bin` (4096 bytes each) |
| `rar5-symlink.rar` | `test_read_format_rar5_symlink.rar` | `file.txt` ("1234\n"), `dir/`, the links `symlink.txt` -> `file.txt` and `dirlink` -> `dir` |
| `rar5-hardlink.rar` | `test_read_format_rar5_hardlink.rar` | `file.txt` and the hard link `hardlink.txt` to it |
| `rar5-encrypted.rar`, `rar4-encrypted.rar` | `test_read_format_rar5_encrypted.rar`, `test_read_format_rar4_encrypted.rar` | encrypted entries (need a password) |
| `volumes.part1.rar` ... `volumes.part8.rar` | `test_read_format_rar5_multiarchive.part01.rar` ... `part08` | one RAR 5 archive in 8 volumes: `home/antek/temp/build/unrar5/libarchive/bin/bsdcat_test` (144608 bytes) and `.../bsdtar_test` (365672 bytes) |
| `old.rar`, `old.r00`, `old.r01` | `test_rar_multivolume_single_file.part1.rar` ... `part3` | one RAR 4 archive in 3 volumes, renamed to the old naming: `LibarchiveAddingTest.html` (20111 bytes) |

The tests check contents by size and FNV-1a 64 hash, taken from `unrar x` of these files.
