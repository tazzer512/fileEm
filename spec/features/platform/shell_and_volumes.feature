@M4
Feature: Launching programs, drives and eject commands
  Programs are started with argument lists, never through a shell. Drives come from the OS's
  mount table with free space; removable ones can be ejected as a whole drive.

  @linux @java:ShellTest.showInFileManagerQuotesApostrophesInTheItemUri
  Scenario: "Show in file manager" escapes the item's URI for D-Bus
    Then the FileManager1 ShowItems argument for "/home/u/it's here.txt" is "['file:///home/u/it%27s%20here.txt']"

  @linux @java:ShellTest.linuxPrefersTheTerminalEnvironmentVariable
  Scenario: $TERMINAL wins
    Given $TERMINAL is "foot" and "foot" and "xterm" are installed
    Then the terminal command for "/home/u/dir" is "foot"

  @linux @java:ShellTest.linuxPassesTheFolderToKnownTerminals
  Scenario Outline: Known terminals get the folder in their own way
    Given only "<terminal>" is installed
    Then the terminal command for "/home/u/dir" is "<command>"
    Examples:
      | terminal       | command                                         |
      | konsole        | konsole --workdir /home/u/dir                   |
      | gnome-terminal | gnome-terminal --working-directory=/home/u/dir  |

  @linux @java:ShellTest.linuxPassesTheFolderToKnownTerminals
  Scenario: No terminal installed
    Given no known terminal is installed and $TERMINAL is unset
    Then there is no terminal command

  @windows @java:ShellTest.semicolonsInAFolderForWindowsTerminalAreEscaped
  Scenario: Windows Terminal's ";" is escaped
    Then the Windows Terminal folder for "C:\a;calc" is "C:\a\;calc"
    And the Windows Terminal folder for "C:\Users\me" is "C:\Users\me"

  @windows @java:ShellTest.macAndWindowsAlwaysHaveATerminal
  Scenario: Windows always has a terminal
    Then the terminal command on Windows is Windows Terminal when installed, else "cmd.exe"

  @windows @new
  Scenario: Files open through ShellExecuteW, never through cmd
    When fileEm opens "a b&c.txt" for real
    Then it calls ShellExecuteW with the path as one argument

  @java:VolumesTest.listsAtLeastTheSystemVolumeWithUniqueExistingRoots
  Scenario: The system drive is listed first, with space
    When the drives are listed
    Then there is at least one drive and no root appears twice
    And every drive has an absolute root and a non-blank label
    And the first is "/" on Linux or the system drive on Windows, an existing folder with a total size above 0

  @linux @java:VolumesTest.linuxEjectUnmountsEveryPartitionThenPowersOffTheDisk
  Scenario: Linux eject commands
    Given the drive "/media/me/stick" is "/dev/sdb1" on disk "/dev/sdb" with a second partition "/dev/sdb2" at "/media/me/two"
    When udisksctl is installed
    Then ejecting runs "udisksctl unmount -b /dev/sdb1", "udisksctl unmount -b /dev/sdb2", then "udisksctl power-off -b /dev/sdb"
    When only gio is installed
    Then ejecting runs "gio mount --eject /media/me/stick"
    When neither is installed
    Then ejecting runs "umount /media/me/stick"
    And a drive without a device gives no commands

  @linux @java:VolumesTest.sameDriveFindsTheOtherMountedPartitionsOfTheDisk
  Scenario: The whole drive: other mounted partitions of the same disk
    Given mounts "/media/me/storage" and "/media/me/photos" on disk "sdb" and "/media/me/other" on disk "sdc"
    Then the drive of "/media/me/storage" is "/media/me/storage, /media/me/photos"
    And the drive of "/media/me/other" is "/media/me/other"
    And the drive of an unknown mount "/media/me/gone" is just "/media/me/gone"

  @linux @java:VolumesTest.deviceForReadsEscapedMountPointsAndTakesTheTopMount
  Scenario: Mount table parsing
    Given a mount table with "/dev/sdb1" on "/media/me/MY\040STICK" and "/dev/sdc1" then "/dev/sdd1" on "/mnt/x"
    Then the device of "/media/me/MY STICK" is "/dev/sdb1"
    And the device of "/mnt/x" is "/dev/sdd1"
    And "/media/me/OTHER" has no device

  @java:VolumesTest.ejectErrorsAreExplainedForPeople
  Scenario Outline: Eject errors in plain words
    Then the eject error "<raw>" is explained as containing "<text>"
    Examples:
      | raw                                              | text          |
      | Error unmounting /dev/sdb1: target is busy       | in use        |
      | Not authorized to perform operation              | not allowed   |
      |   something odd                                  | something odd |

  @java:VolumesTest.ejectErrorsAreExplainedForPeople
  Scenario: An empty eject error still explains something
    Then an empty eject error gives a non-blank explanation

  @java:VolumesTest.onlyRemovableVolumesAreEjectableByDefault
  Scenario: Only removable drives are ejectable
    Then a removable drive is ejectable
    And the system drive is not ejectable
    And a network drive is not ejectable

  @linux @new
  Scenario: What counts as removable on Linux
    Then a drive on a USB or MMC bus is removable
    And a drive mounted by the desktop under "/media" or "/run/media" is removable
    And an internal disk under "/mnt" is not

  @windows @new
  Scenario: Windows drives
    Then removable and CD drives are ejectable
    And fixed drives are not
    And the tree's drives section is called "This PC"

  @slow @new
  Scenario: A hung drive never blocks the drive poller
    Given a drive whose free-space lookup hangs
    When the drives are polled every 5 s for 20 s
    Then every poll finished on time
    And only one lookup for that drive is stuck
