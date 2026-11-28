Feature: Skip stubs hide nothing in later milestones
  Checked by the ctest "bdd-stubs" (not part of spec/features). A step whose real definition
  belongs to a later milestone skips a scenario of an earlier one, and stays undefined (pending) in
  a scenario of that milestone or later. M16 is the plan's last milestone: the stub stands for one after it.

  @M16
  Scenario: A stub for a later milestone in an M16 scenario is skipped
    Then a step of a milestone after the last one

  @M17
  Scenario: A stub for a later milestone in its own milestone stays pending
    Then a step of a milestone after the last one
