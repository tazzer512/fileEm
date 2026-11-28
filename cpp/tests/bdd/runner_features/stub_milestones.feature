Feature: Skip stubs hide nothing in later milestones
  Checked by the ctest "bdd-stubs" (not part of spec/features). A step whose real definition
  belongs to a later milestone skips a scenario of an earlier one, and stays undefined (pending) in
  a scenario of that milestone or later.

  @M13
  Scenario: A stub for M14 in an M13 scenario is skipped
    Given fileEm is showing <tmp> with the bookmarks window open

  @M14
  Scenario: A stub for M14 in an M14 scenario stays pending
    Given fileEm is showing <tmp> with the bookmarks window open
