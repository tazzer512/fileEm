@M5
Feature: Searching a folder tree by name
  Patterns split at spaces and ";" (quotes keep spaces). A name matches any plain term and no
  "!" term. The walk never follows links, skips hidden items unless asked, reports unreadable
  folders and keeps going, and stops when interrupted or when the listener has enough.

  Background:
    Given the files:
      | path              | content |
      | top.jpg           | x       |
      | photos.jpg        | x       |
      | notes.txt         | x       |
      | a/b/Deep.JPG      | x       |
      | a/b/song.mp3      | x       |
      | a/b/2019_09_08.txt | x      |

  @java:FileSearchTest.wildcardsAndPlainText
  Scenario: Wildcards and plain text
    Then searching <tmp> for "*.jpg" finds "a/b/Deep.JPG, photos.jpg, top.jpg"
    And searching <tmp> for "2019_09" finds "a/b/2019_09_08.txt"
    And searching <tmp> for "?op.*" finds "top.jpg"

  @java:FileSearchTest.spacesSeparateTermsAndAnExclamationMarkExcludes
  Scenario: Several terms, exclusions and quotes
    Then searching <tmp> for "*.jpg *.mp3" finds "a/b/Deep.JPG, a/b/song.mp3, photos.jpg, top.jpg"
    And searching <tmp> for "*.jpg;*.txt !top*" finds "a/b/2019_09_08.txt, a/b/Deep.JPG, notes.txt, photos.jpg"
    And searching <tmp> for "!*.jpg" finds every item except the jpgs
    And a quoted term "\"my file*\"" matches "my file 1.txt"

  @java:FileSearchTest.exclusionsApplyInEveryFolder
  Scenario: Exclusions apply in every folder
    Then searching <tmp> for "* !*.mp3" finds nothing ending in ".mp3"

  @java:FileSearchTest.searchesEveryFolderBelowAndFindsFoldersToo
  Scenario: Every folder below is searched and folders are found too
    Then searching <tmp> for "b" finds the folder "a/b"

  @java:FileSearchTest.theFolderSearchedIsNotAResultItself
  Scenario: The searched folder is not a result
    Given a folder "match"
    Then searching "match" for "match" finds nothing

  @java:FileSearchTest.hiddenItemsAndEverythingInHiddenFoldersOnlyWhenAsked
  Scenario: Hidden items only when asked
    Given the files:
      | path         | content |
      | .hidden/y.log | x      |
      | sub/.z.log   | x       |
      | x.log        | x       |
    Then searching <tmp> for "*.log" finds "x.log"
    And searching <tmp> for "*.log" with hidden items finds ".hidden/y.log, sub/.z.log, x.log"

  @java:FileSearchTest.linksAreFoundButNotFollowed
  Scenario: Links are found but not followed
    Given a folder "elsewhere" containing "inside.jpg"
    And a link "a/link" to "elsewhere"
    Then searching "a" for "*" finds "a/link" but nothing below it

  @java:FileSearchTest.aLinkedFolderIsSearchedThroughItsTargetUnderItsOwnPath
  Scenario: A linked start folder is searched through its target
    Given a link "start" to "a"
    Then searching "start" for "*.mp3" finds "start/b/song.mp3"

  @linux @java:FileSearchTest.unreadableFoldersAreSkippedAndReported
  Scenario: Unreadable folders are skipped and reported
    Given the folder "a" cannot be read
    When I search <tmp> for "*"
    Then "top.jpg" is found
    And 1 unreadable folder is reported
    And the search finishes normally

  @java:FileSearchTest.stopsWhenTheListenerHasEnoughOrTheThreadIsInterrupted
  Scenario: The search stops when it has enough or is interrupted
    Given 500 files in "many"
    When I search "many" with a listener that wants 10 results
    Then it stops after about 10 results
    When I search "many" and interrupt the thread after the first result
    Then it stops without reporting the rest

  @java:FileSearchTest.aMissingFolderOrAFileIsAnError
  Scenario: Searching a missing folder or a file is an error
    Then searching "missing" for "*" fails
    And searching "top.jpg" for "*" fails
