@M1
Feature: Natural sort order and number, size and date formats
  Names sort the way people count ("file2" before "file10"), ignoring case. Sizes use binary units
  with three significant digits; counts and exact sizes use grouping (tests fix the US locale).

  @java:NaturalOrderTest.comparesDigitRunsNumerically
  Scenario: Digit runs compare as numbers
    When I sort the names "file10.txt, file2.txt, file100, file1.txt, file02.txt" naturally
    Then the order is "file1.txt, file02.txt, file2.txt, file10.txt, file100"

  @java:NaturalOrderTest.ignoresCase
  Scenario Outline: Case is ignored
    Then "<a>" sorts before "<b>"
    Examples:
      | a     | b      |
      | apple | Banana |
      | Apple | banana |
      | ABC   | abd    |

  @java:NaturalOrderTest.shorterPrefixSortsFirstAndEqualIsZero
  Scenario: A shorter prefix sorts first and equal names compare equal
    Then "abc" sorts before "abcd"
    And "" sorts before "a"
    And "same" compares equal to "same"

  @java:NaturalOrderTest.handlesHugeNumbersWithoutOverflow
  Scenario: Numbers longer than any integer type still compare by value
    Then "x99999999999999999999" sorts before "x100000000000000000000"

  @java:NaturalOrderTest.isAConsistentComparator
  Scenario: The order is a consistent total order
    Given a mix of names with digits, case variants, leading zeros and empty strings
    Then comparing any two names in both directions gives opposite signs
    And only identical strings compare equal

  @java:FormatsTest.sizesUseBinaryUnitsWithThreeSignificantDigits
  Scenario Outline: Sizes
    Then the size <bytes> is shown as "<text>"
    Examples:
      | bytes               | text      |
      | -1                  |           |
      | 0                   | 0 bytes   |
      | 1                   | 1 byte    |
      | 1023                | 1023 bytes |
      | 1024                | 1.00 KB   |
      | 1536                | 1.50 KB   |
      | 10240               | 10.0 KB   |
      | 102400              | 100 KB    |
      | 1048576             | 1.00 MB   |
      | 1073741824          | 1.00 GB   |
      | 9223372036854775807 | 8.00 EB   |

  @java:FormatsTest.exactAndCountUseGrouping
  Scenario: Exact sizes and counts use digit grouping
    Then the exact size 1234567 is shown as "1,234,567 bytes"
    And the count 1000 is shown as "1,000"
    And the size with exact bytes of 1234567 is shown as "1.18 MB (1,234,567 bytes)"
    And the size with exact bytes of 12 is shown as "12 bytes"

  @java:FormatsTest.datesHandleNull
  Scenario: Dates
    Then a missing date is shown as ""
    And the epoch is shown as a non-empty short date and a non-empty long date
