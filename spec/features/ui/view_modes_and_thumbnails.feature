@ui @M11
Feature: View modes, item sizes and thumbnails
  Explorer's eight views per tab: Extra large, Large, Medium and Small icons, List, Details,
  Tiles, Content. Every view shares the list's items, sorting, selection and commands. Icon views
  and Tiles can be sized; icons of 48 px and up show thumbnails.

  @java:MainWindowUiTest.theViewMenuHasExplorersModesAndSwitchesTheFileView
  Scenario: The View menu lists Explorer's views and every view shows the same items
    Given a folder "sub" and the files "a.txt, b.txt"
    And fileEm is showing <tmp>
    When I select "a.txt"
    Then the View menu offers "Extra large icons, Large icons, Medium icons, Small icons, List, Details, Tiles, Content" in that order
    And for every view, choosing it shows "sub, a.txt, b.txt" in that view and keeps "a.txt" selected

  @java:MainWindowUiTest.ctrlShiftDigitsAndCtrlWheelSwitchTheView
  Scenario: Ctrl+Shift+1…8 and Ctrl+wheel switch the view
    Given fileEm is showing <tmp>
    When I press "Ctrl+Shift+5"
    Then the view is "List"
    When I press "Ctrl+Shift+6"
    Then the view is "Details"
    When I turn the wheel up with Ctrl held
    Then the view is "List"
    When I turn the wheel down with Ctrl held
    Then the view is "Details"

  @java:MainWindowUiTest.viewAndSortButtonsSitBetweenTheAddressBarAndTheFilter
  Scenario: The view and sort buttons sit between the address bar and the filter
    Given fileEm is showing <tmp>
    Then the tab's bar holds "address, view, sort, filter" from left to right

  @java:MainWindowUiTest.theFilterBoxIsAboutThirtyPercentNarrowerThanItsDefault
  Scenario: The filter box is about 70% of its default width
    Given fileEm is showing <tmp>
    Then the filter box is between 66% and 74% of a default text field's width

  @java:MainWindowUiTest.theViewButtonSwitchesThisTabsViewAndShowsItsIcon
  Scenario: The view button switches this tab's view and shows its icon
    Given fileEm is showing <tmp>
    Then the view button shows the "Details" icon
    When I choose "Tiles" from the view button
    Then the view is "Tiles" and the view button shows the "Tiles" icon
    And the view button's menu marks "Tiles"
    When I press "Ctrl+Shift+2"
    Then the view button shows the "Large icons" icon

  @java:MainWindowUiTest.theSortButtonSortsAndShowsTheDirection
  Scenario: The sort button sorts and shows the direction
    Given a file "a.txt" of 10 bytes and a file "b.txt" of 1 bytes
    And fileEm is showing <tmp>
    Then the sort button shows the ascending icon
    When I choose "Size" and then "Descending" from the sort button
    Then the sort button shows the descending icon with the tooltip "Sort by Size, descending"
    And the list is sorted by "size"

  @java:MainWindowUiTest.sizeButtonsShowOnlyInIconViewsAndTiles
  Scenario Outline: The + and − buttons show only where items can be sized
    Given fileEm is showing <tmp> in the "<view>" view
    Then the size buttons are <shown>
    Examples:
      | view              | shown  |
      | Extra large icons | shown  |
      | Large icons       | shown  |
      | Medium icons      | shown  |
      | Small icons       | shown  |
      | List              | hidden |
      | Details           | hidden |
      | Tiles             | shown  |
      | Content           | hidden |

  @java:MainWindowUiTest.plusAndMinusResizeTheItemsWithinLimits
  Scenario: + and − resize by 25% within 16–320 px
    Given fileEm is showing <tmp> in the "Large icons" view
    Then the icons are 96 px
    When I click "+"
    Then the icons are 120 px
    When I click "−" twice
    Then the icons are 77 px
    When I switch to "Small icons" and click "−" until it is disabled
    Then the icons are 16 px
    When I switch to "Extra large icons" and click "+" until it is disabled
    Then the icons are at most 320 px

  @java:MainWindowUiTest.theSizeSliderSizesFreelyWithTheDefaultInTheMiddle
  Scenario: The size slider: default in the middle, limits at the ends
    Given fileEm is showing <tmp> in the "Details" view
    Then the size slider is hidden
    When I switch to "Large icons"
    Then the size slider is shown at the middle
    When I move the slider to the right end
    Then the icons are 320 px and "+" is disabled
    When I move the slider to the left end
    Then the icons are 16 px
    When I move the slider halfway to the right
    Then the icons are between 96 and 320 px
    When I move the slider just next to the middle
    Then it snaps to the middle and the icons are 96 px
    When I click "+"
    Then the icons are 120 px and the slider moved right
    When I switch to "Tiles"
    Then the slider is at the middle
    When I switch back to "Large icons"
    Then the slider is right of the middle

  @new
  Scenario: Double-clicking the slider goes back to the default size
    Given fileEm is showing <tmp> in the "Large icons" view with the icons at 200 px
    When I double-click the size slider
    Then the icons are 96 px

  @java:MainWindowUiTest.fractionalSizesSurviveTheSession
  Scenario: Fractional sizes survive a restart
    Given fileEm is showing <tmp> in the "Large icons" view
    When I move the slider to a position between two steps
    And fileEm restarts with the same session
    Then the icons have the same size in pixels

  @java:MainWindowUiTest.eachViewKeepsItsOwnSizeAndTheShortcutsWork
  Scenario: Each view keeps its own size; Ctrl++ and Ctrl+− work
    Given fileEm is showing <tmp> in the "Tiles" view
    When I press "Ctrl+Plus"
    Then the tiles' icons are 60 px
    When I switch to "Medium icons"
    Then the icons are 48 px
    When I switch to "Tiles"
    Then the icons are 60 px
    When fileEm restarts with the same session
    Then the view is "Tiles" with 60 px icons
    And the session has "left.tab.0.size" mentioning "tiles:"
    When I press "Ctrl+Minus" twice
    Then the icons are 38 px

  @java:MainWindowUiTest.viewModesAreSavedPerTabAndNewTabsUseTheCurrentOne
  Scenario: Views are saved per tab; new tabs inherit the current view
    Given fileEm is showing <tmp> in the "Tiles" view
    When I press "Ctrl+T"
    Then the new tab is in the "Tiles" view
    When I switch the new tab to "List"
    And fileEm restarts with the same session
    Then the tabs' views are "Tiles, List"

  @java:MainWindowUiTest.clickingInTheGridSelectsLikeExplorerAndDoubleClickOpens
  Scenario: Clicking in the grid selects like Explorer; double-click opens
    Given the files "a.txt, b.txt, c.txt" and a folder "sub/inner"
    And fileEm is showing <tmp> in the "Large icons" view
    When I click "a.txt"
    Then "a.txt" is selected
    When I Ctrl-click "c.txt"
    Then "a.txt, c.txt" is selected
    When I click "b.txt" and Shift-click "c.txt"
    Then "b.txt, c.txt" is selected
    And the grid has the keyboard focus
    When I double-click "sub"
    Then the tab shows "sub"

  @java:MainWindowUiTest.arrowKeysFollowTheGridLayout
  Scenario: Arrow keys follow the grid layout
    Given 39 files "f01.txt" … "f39.txt"
    And fileEm is showing <tmp> in the "Medium icons" view
    Then the grid shows several items per row
    When I click "f01.txt" and press "Down"
    Then the item one row below is selected
    When I press "Shift+Left"
    Then that item and the one before it are selected
    When I press "End"
    Then "f39.txt" is selected
    When I switch to "List", click "f01.txt" and press "Down"
    Then "f02.txt" is selected, because List runs down the columns
    When I press "Right"
    Then the item one column further is selected

  @java:MainWindowUiTest.aBoxDraggedInTheGridSelectsTheItemsItTouches
  Scenario: A box in the grid selects the items it touches
    Given the files "a.txt, b.txt, c.txt"
    And fileEm is showing <tmp> in the "Large icons" view
    When I drag a box from the empty space right of "c.txt" left into "b.txt"
    Then the selection box is shown while dragging
    And after release "b.txt, c.txt" is selected and the box is hidden
    When I click empty space in the grid
    Then nothing is selected

  @java:MainWindowUiTest.dragAFileOntoAFolderInTheGrid
  Scenario: Drag a file onto a folder in the grid
    Given a file "g.txt" containing "g" and a folder "into"
    And fileEm is showing <tmp> in the "Large icons" view
    When I drag "g.txt" onto "into" with a single press
    And I click "Move" in the drop question
    Then the file "into/g.txt" exists
    And no program was launched

  @java:MainWindowUiTest.gridContextMenusTargetTheItemOrTheFolder
  Scenario: Grid menus target the item or the folder
    Given the files "a.txt, b.txt"
    And fileEm is showing <tmp> in the "Large icons" view
    When I right-click "b.txt"
    Then "b.txt" is selected and the menu offers "Open"
    When I right-click empty space in the grid
    Then the menu offers "View"

  @java:MainWindowUiTest.typeAheadWorksInTheGrid
  Scenario: Type-ahead in the grid
    Given the files "alpha.txt, notes.txt, zulu.txt"
    And fileEm is showing <tmp> in the "Large icons" view
    When I type "no"
    Then "notes.txt" is selected

  @java:MainWindowUiTest.imagesShowAsThumbnailsInTheBigIconViews
  Scenario: Images show as thumbnails in the big icon views
    Given a PNG "pic.png" and a file "doc.txt"
    And fileEm is showing <tmp> in the "Large icons" view
    Then "pic.png" shows a thumbnail
    And "doc.txt" shows its type icon
    When I switch to "Small icons"
    Then "pic.png" shows its type icon

  @java:MainWindowUiTest.photoshopFilesShowAPreviewInTheIconViews
  Scenario: Photoshop files show thumbnails
    Given a 2×2 red raw RGB Photoshop file "red.psd" and a file "z.txt"
    And fileEm is showing <tmp> in the "Large icons" view
    Then "red.psd" shows a red thumbnail at its load size
    And "z.txt" shows its type icon

  @java:MainWindowUiTest.cameraRawFilesShowAPreviewInTheIconViews
  Scenario: Camera raws show thumbnails
    Given a CR2 "photo.cr2" with an embedded JPEG and a file "z.txt"
    And fileEm is showing <tmp> in the "Large icons" view
    Then "photo.cr2" shows a thumbnail
    And "z.txt" shows its type icon

  @java:MainWindowUiTest.jpeg2000AndPpmImagesArePreviewedAndShowAsThumbnails
  Scenario: JPEG 2000 and PPM show thumbnails; a broken file keeps its icon
    Given the files "red-blue.j2k" (OpenJPEG), "pixels.ppm", "plain.txt" and a broken "broken.jp2"
    And fileEm is showing <tmp> in the "Large icons" view
    Then "red-blue.j2k" and "pixels.ppm" show thumbnails
    And "broken.jp2" shows its type icon

  @new
  Scenario: Thumbnails load at fixed sizes and late results are dropped
    Given 300 PNG files
    And fileEm is showing <tmp> in the "Large icons" view
    When I scroll to the end quickly
    Then only items in view were decoded at 96 px
    And no cell shows a thumbnail of another file
