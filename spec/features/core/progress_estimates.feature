@M1
Feature: Time-left estimates and the progress line
  Speed and time left come from a sliding 10 s window, nothing before 2 s of measuring, and no
  guess while paused, waiting for an answer or without progress.

  @java:EtaTest.noEstimateUntilItHasMeasuredForAWhile
  Scenario: No estimate during the first seconds
    Given an estimate started at 0 s
    When 10 MB are done after 1 s
    Then there is no time left for a 100 MB job
    But the rate is above zero

  @java:EtaTest.aSteadyRateGivesTheRemainingTime
  Scenario: A steady rate gives the remaining time
    Given an estimate started at 0 s
    When 10 MB are done every second for 4 s
    Then the rate is 10 MB/s
    And 6 s are left of a 100 MB job

  @java:EtaTest.theEstimateFollowsAChangeInSpeed
  Scenario: After a full window only the new speed counts
    Given an estimate measuring 10 MB/s for 10 s
    When the speed drops to 1 MB/s for 11 s
    Then the rate is about 1 MB/s
    And about 60 s are left for 60 MB more

  @java:EtaTest.aResetForgetsThePauseSoWaitingDoesNotLookSlow
  Scenario: Pausing does not count as slow progress
    Given an estimate measuring 10 MB/s for 5 s
    When the estimate is reset for a pause of 30 s and progress resumes at 10 MB/s
    Then there is no time left right after resuming
    And after 3 s the rate is 10 MB/s again

  @java:EtaTest.noProgressMeansNoEstimateRatherThanInfinity
  Scenario: No progress means no estimate
    Given an estimate measuring 0 MB/s for 5 s
    Then there is no time left for a 100 MB job
    And the formatted time left is ""

  @java:EtaTest.timesAreRoundedToWhatPeopleExpect
  Scenario Outline: Time left wording
    Then <seconds> seconds left is shown as "<text>"
    Examples:
      | seconds | text                  |
      | 0       | Almost done           |
      | 4       | Almost done           |
      | 7       | About 10 seconds left |
      | 45      | About 45 seconds left |
      | 58      | About 1 minute left   |
      | 80      | About 1 minute left   |
      | 100     | About 2 minutes left  |
      | 3540    | About 59 minutes left |
      | 3599    | About 1 hour left     |
      | 3600    | About 1 hour left     |
      | 10810   | About 3 hours left    |
      | 7500    | About 2 h 5 min left  |
      | 108000  | More than a day left  |
      | 288000  | More than 3 days left |

  @java:MainWindowUiTest.theProgressLineShowsSpeedAndTimeLeftOnceKnown
  Scenario Outline: The progress row's detail line
    Then the detail line for fraction <fraction>, done <done>, total <total>, <unit>, <state>, estimate "<eta>" is "<line>"
    Examples:
      | fraction | done | total | unit  | state   | eta                                  | line                                                                   |
      | -1       | 0    | 0     | bytes | running |                                      |                                                                        |
      | 0.25     | 1024 | 4096  | bytes | running |                                      | 25%   ·   1.00 KB of 4.00 KB                                           |
      | 0.25     | 1024 | 4096  | bytes | running | 2.00 MB/s   ·   About 5 seconds left | 25%   ·   1.00 KB of 4.00 KB   ·   2.00 MB/s   ·   About 5 seconds left |
      | 0.5      | 2    | 4     | items | paused  | About 5 seconds left                 | Paused   ·   50%   ·   2 of 4 items                                    |
