Feature: Skip stubs hide nothing in later milestones
  Checked by the ctest "bdd-stubs" (not part of spec/features). A step whose real definition
  belongs to a later milestone skips a scenario of an earlier one, and stays undefined (pending) in
  a scenario of that milestone or later.

  @M15
  Scenario: A stub for M16 in an M15 scenario is skipped
    Then the install script's .desktop entry has StartupWMClass "com.fileem.FileEm"

  @M16
  Scenario: A stub for M16 in an M16 scenario stays pending
    Then the install script's .desktop entry has StartupWMClass "com.fileem.FileEm"
