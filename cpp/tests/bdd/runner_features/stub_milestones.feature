Feature: Skip stubs hide nothing in later milestones
  Checked by the ctest "bdd-stubs" (not part of spec/features).

  @M7
  Scenario: A stub in an M7 scenario is skipped
    Given the left side has 2 tabs

  @M9
  Scenario: A stub in a later scenario stays pending
    Given the left side has 2 tabs
