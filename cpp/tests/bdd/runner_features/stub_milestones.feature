Feature: Skip stubs hide nothing in later milestones
  Checked by the ctest "bdd-stubs" (not part of spec/features). A step whose real definition
  belongs to a later milestone skips a scenario of an earlier one, and stays undefined (pending) in
  a scenario of that milestone or later.

  @M8
  Scenario: A stub for M9 in an M8 scenario is skipped
    Given "Copy to other side" and "Move to other side" are disabled in the file menu

  @M9
  Scenario: A stub for M9 in an M9 scenario stays pending
    Given "Copy to other side" and "Move to other side" are disabled in the file menu
