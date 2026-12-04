@ui @M12
Feature: The preview pane
  F3 or the toolbar's eye button shows the active tab's selected file in a separate window or
  docked to the right of the main window. Loading happens in the background; quick selection
  changes load only the last one.

  @java:MainWindowUiTest.thePreviewWindowIsSwitchedOnAndOffWithF3TheToolbarOrByClosingIt
  Scenario: F3, the toolbar button, Escape and closing switch it
    Given fileEm is showing <tmp>
    Then the preview is off
    When I press "F3"
    Then the preview window is shown and the toolbar button is pressed
    When I press "F3"
    Then the preview is off
    When I click the toolbar's preview button
    Then the preview window is shown
    When I close the preview window
    Then the preview is off and the toolbar button is not pressed
    When I press "F3" and then "Escape" in the preview window
    Then the preview is off

  @java:MainWindowUiTest.anImagePreviewCanBeZoomedFittedAndPanned
  Scenario: Images zoom, fit and pan
    Given a 2000×1500 PNG "big.png"
    And fileEm is showing <tmp> with the preview on
    When I select "big.png"
    Then the image is fitted with a zoom below 1
    When I click "100%"
    Then the zoom is 1
    When I click "Zoom in"
    Then the zoom is 1.25
    When I click "Zoom out" twice
    Then the zoom is 0.8
    # Java pans with four arrow buttons; the C++ app dropped them at the user's request (2026-11-30): a drag pans
    When I drag the picture to the left and up
    Then the view moved right and down
    When I drag the picture to the right
    Then the view moved back left
    When I click "Fit"
    Then the image is fitted with a zoom below 1

  @new
  Scenario: Fit never enlarges; Ctrl+wheel zooms; dragging pans
    Given a 20×10 PNG "tiny.png"
    And fileEm is showing <tmp> with the preview on
    When I select "tiny.png"
    Then the zoom is 1
    When I turn the wheel up with Ctrl held over the image
    Then the zoom is 1.25

  @java:MainWindowUiTest.textFilesShowTheirTextAndZoomChangesTheFont
  Scenario: Text files show their text; zoom changes the font
    Given a file "a.txt" containing "hello preview"
    And a file "data.bin" with NUL bytes
    And a folder "sub"
    And fileEm is showing <tmp> with the preview on
    When I select "a.txt"
    Then the preview shows the text "hello preview"
    When I click "Zoom in"
    Then the zoom is 1.25 and the text font is 25% bigger
    When I select "data.bin"
    Then the preview shows a message instead of text
    When I select "sub"
    Then the preview shows the folder's details

  @new
  Scenario: Long text is shown whole, the rest read after its start
    Given a file "long.txt" of 400000 bytes of text
    And fileEm is showing <tmp> with the preview on
    When I select "long.txt"
    Then the preview shows all of "long.txt"

  @java:MainWindowUiTest.quickSelectionChangesOnlyLoadTheLastOne
  Scenario: Quick selection changes load only the last one
    Given the files "one.txt, two.txt, three.txt"
    And fileEm is showing <tmp> with the preview on
    When I select "one.txt", "two.txt" and "three.txt" within 50 ms
    Then the preview shows "three.txt"
    And "one.txt" and "two.txt" were never loaded

  @java:MainWindowUiTest.photoshopFilesArePreviewed
  Scenario: Photoshop files are previewed
    Given a 2×2 red raw RGB Photoshop file "red.psd"
    And fileEm is showing <tmp> with the preview on
    When I select "red.psd"
    Then the preview shows a 2×2 red image

  @java:MainWindowUiTest.cameraRawFilesArePreviewedUpright
  Scenario: Camera raws are previewed upright
    Given a raw "photo.cr2" whose embedded 60×40 JPEG is red on its left half, with orientation 6
    And fileEm is showing <tmp> with the preview on
    When I select "photo.cr2"
    Then the preview shows a 40×60 image
    And its top half is red and its bottom half black

  @java:MainWindowUiTest.jpeg2000AndPpmImagesArePreviewedAndShowAsThumbnails
  Scenario: JPEG 2000 and PPM are previewed
    Given the OpenJPEG file "red-blue.j2k" and a 2×1 PPM "pixels.ppm" of green then white
    And fileEm is showing <tmp> with the preview on
    When I select "red-blue.j2k"
    Then the preview shows a 120-pixel-wide image, red at (10,40) and blue at (110,40)
    When I select "pixels.ppm"
    Then the preview's pixel (0,0) is green and (1,0) white

  @new
  Scenario: Images without a preview show their details
    Given a DNG "merged.dng" without an embedded JPEG
    And fileEm is showing <tmp> with the preview on
    When I select "merged.dng"
    Then the preview says there is no preview and shows the file's details

  @java:MainWindowUiTest.thePreviewDocksIntoTheMainWindowAndFloatsAgain
  Scenario: The preview docks into the main window and floats again
    Given fileEm is showing <tmp> with the preview on
    Then the preview's close button is hidden
    When I click the preview's dock button
    Then the preview is docked in the main window with a close button
    And the preview window is hidden
    When I click the preview's dock button again
    Then the preview floats in its own window
    When I dock it and click its close button
    Then the preview is off

  @java:MainWindowUiTest.aDockedPreviewIsRememberedInTheSession
  Scenario: A docked preview is remembered
    Given fileEm is showing <tmp> with the preview docked
    Then the session has "preview.docked" = "true"
    When fileEm restarts with the same session
    Then the preview is docked and the preview window is hidden

  @java:MainWindowUiTest.thePreviewIsRememberedInTheSession
  Scenario: The preview window and its size are remembered
    Given fileEm is showing <tmp> with the preview on
    When I make the preview window 700 px wide
    Then the session has "preview.enabled" = "true"
    When fileEm restarts with the same session
    Then the preview window is shown and more than 600 px wide

  @new
  Scenario: Arrow keys still move through the files while the preview window is shown
    Given the files "a.txt, b.txt"
    And fileEm is showing <tmp> with the preview on
    When I select "a.txt" and press "Down"
    Then the preview shows "b.txt"
