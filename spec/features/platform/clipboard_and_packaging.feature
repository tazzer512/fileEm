Feature: OS clipboard formats, version, icons and packaging
  The file clipboard is the OS clipboard, so other file managers paste what fileEm copies and the
  other way round. One version number for the whole project.

  @M4 @linux @new
  Scenario: Copied files are offered in the formats Linux file managers read
    When I put "a.txt, b.txt" on the clipboard as a copy
    Then the clipboard has "x-special/gnome-copied-files" = "copy\nfile:///…/a.txt\nfile:///…/b.txt"
    And "text/uri-list" lists both file URIs
    And the plain text lists both paths

  @M4 @linux @new
  Scenario: Cut files say "cut"
    When I put "a.txt" on the clipboard as a cut
    Then "x-special/gnome-copied-files" starts with "cut"

  @M4 @windows @new
  Scenario: Copied files are offered as CF_HDROP with a drop effect
    When I put "a.txt" on the clipboard as a cut
    Then the clipboard has CF_HDROP with "a.txt"
    And "Preferred DropEffect" is MOVE

  @M4 @new
  Scenario: Files copied in another file manager can be pasted
    Given another application put "x.txt" on the clipboard as a copy in the platform's format
    Then fileEm reads the clipboard as a copy of "x.txt"

  @M4 @new
  Scenario: Non-UTF-8 and odd names survive the clipboard
    Given a file named with spaces, "#", "%" and non-ASCII characters
    When I put it on the clipboard and read it back
    Then the same path comes back

  @M0 @java:AppInfoTest.theVersionIsThePackagedAppVersionFromThePom
  Scenario: One version number
    Then the C++ app's version equals "app.version" in pom.xml and the workspace version in Cargo.toml

  @M15 @java:AppInfoTest.theAboutTextHasVersionBuildDateJavaAndOs
  Scenario: The About text
    Then the About text starts with "Version <version>\nBuilt <yyyy-mm-dd>"
    And it names the Qt version and the operating system

  @M15 @java:IconsTest.appIconLoadsInEverySize
  Scenario: The app icon comes in every size
    Then the app icon loads in 8 sizes from 16 to 512 px, each exactly its size
    And it is loaded only once

  @M15 @ui @java:IconsTest.dialogsGetTheAppIcon
  Scenario: Every window and dialog has the app icon
    When a dialog opens
    Then it has the app icon

  @M16 @linux @java:PackagingTest.linuxLauncherEntryMatchesTheWindowClass
  Scenario: The Linux launcher entry matches the window's app id
    Then the install script's .desktop entry has StartupWMClass "com.fileem.FileEm"
    And the app sets its desktop file name / Wayland app id to "com.fileem.FileEm"

  @M16 @java:PackagingTest.everyPlatformHasAnAppIconAndTheDistProfileUsesThem
  Scenario: Every platform's package has the app icon
    Then a non-empty PNG icon set exists for Linux and an .ico for Windows
    And the packaging scripts use them

  @M16 @java:PackagingTest.trimmedRuntimeKeepsTheModulesJdepsCannotSee
  Scenario: The package carries every runtime library it loads by name
    Then the Windows package holds the Qt platform plugin "qwindows", and the image format plugins it loads
    And the Linux package holds the "xcb" and "wayland" platform plugins and the image format plugins

  @M16 @java:PackagingTest.javaFxMayLoadItsNativeLibrariesEverywhereTheAppStarts
  Scenario: The app starts the same way everywhere it is launched
    Then the packaged app, the development build and the test runs all start without missing-library or plugin errors

  @M16 @linux @new
  Scenario: Install per user and uninstall
    When the install script runs with XDG_DATA_HOME in a temp folder
    Then the binary, the .desktop entry and the icons are installed there
    And uninstalling removes them but keeps the settings
