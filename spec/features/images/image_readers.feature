@M5
Feature: Reading images for thumbnails and the preview
  One decode(path, max side) for every format: never enlarged, upright, and "nothing" (not an
  error, not garbage) for what it can't show. A picture's size is checked before decoding, so a
  lying header never decides an allocation.

  # ---- Photoshop (PSD/PSB) ----

  @java:PsdReaderTest.rawRgbAtFullSize
  Scenario: Raw RGB at full size
    Given a 4×2 raw RGB Photoshop file with known pixels
    When I decode it with a limit of 100 px
    Then the image is 4×2 with exactly those pixels

  @java:PsdReaderTest.rleRgbIsScaledDownReadingOnlyTheRowsItNeeds
  Scenario: RLE RGB is scaled down reading only the rows it needs
    Given a 400×300 RLE-compressed RGB Photoshop file
    When I decode it with a limit of 100 px
    Then the image is 100×75 with the right colours
    And only the sampled rows were decompressed

  @java:PsdReaderTest.aFourthRgbChannelIsTransparency
  Scenario: A fourth channel is transparency
    Given a 2×1 RGBA Photoshop file with a half-transparent pixel
    Then the decoded pixel keeps that alpha

  @java:PsdReaderTest.sixteenBitGrayscaleUsesTheHighByte
  Scenario: 16-bit grey uses the high byte
    Given a 16-bit greyscale Photoshop file with value 0x8040
    Then the decoded pixel is grey 0x80

  @java:PsdReaderTest.cmykIsStoredInvertedAndConvertedToRgb
  Scenario: CMYK is stored inverted and converted to RGB
    Given a CMYK Photoshop file with a pure cyan pixel
    Then the decoded pixel is cyan in RGB

  @java:PsdReaderTest.indexedColorsComeFromThePalette
  Scenario: Indexed colours come from the palette
    Given an indexed Photoshop file whose palette maps 1 to green
    Then the decoded pixel with index 1 is green

  @java:PsdReaderTest.bigDocumentsInPsbFormatAreReadToo
  Scenario: PSB documents are read too
    Given a PSB file with RLE data
    Then it decodes like the same PSD

  @java:PsdReaderTest.withoutAUsableCompositeTheEmbeddedJpegIsUsed
  Scenario: Without a usable composite the embedded JPEG thumbnail is used
    Given a Photoshop file in an unsupported mode with an embedded JPEG thumbnail
    Then the embedded JPEG is decoded

  @java:PsdReaderTest.damagedOrUnsupportedFilesGiveNoPreviewInsteadOfGarbage
  Scenario: Damaged or unsupported files give nothing
    Then a truncated Photoshop file decodes to nothing
    And a Photoshop file claiming 300000×300000 px decodes to nothing without allocating it
    And a file with a wrong signature decodes to nothing

  @java:PsdReaderTest.psdAndPsbAreRecognised
  Scenario: PSD and PSB are recognised by extension
    Then "a.psd" and "B.PSB" are Photoshop files and "a.png" is not

  # ---- camera raw ----

  @java:RawReaderTest.knowsRawExtensions
  Scenario: Raw extensions
    Then "cr2, cr3, nef, arw, dng, raf, orf, rw2, pef" are camera raw extensions
    And "jpg" is not

  @java:RawReaderTest.cr2PicksTheRightEmbeddedJpegAndSkipsTheRawData
  Scenario: CR2: the right embedded JPEG, never the lossless raw data
    Given a CR2 file with a 160×120 JPEG, a 1600×1200 JPEG and lossless sensor data that also starts with FFD8
    Then a thumbnail of 100 px uses the 160×120 JPEG
    And the preview uses the 1600×1200 JPEG
    And the sensor data is never chosen

  @java:RawReaderTest.bigEndianSubIfdsAsInNikonFiles
  Scenario: Big-endian sub-IFDs as in Nikon files
    Given a big-endian NEF with its preview JPEG in a sub-IFD
    Then the preview JPEG is found

  @java:RawReaderTest.panasonicRw2KeepsItsJpegInATagOfItsOwn
  Scenario: Panasonic RW2 keeps its JPEG in tag 0x2E
    Given an RW2 file with a JPEG in tag 0x2E
    Then the JPEG is found

  @java:RawReaderTest.fujifilmRafTakesTheOrientationFromTheJpeg
  Scenario: Fujifilm RAF: the JPEG from the header, orientation from its EXIF
    Given a RAF file whose embedded JPEG has orientation 6
    Then the decoded image is turned 90° clockwise

  @java:RawReaderTest.canonCr3PreviewBoxAndOrientation
  Scenario: Canon CR3: the PRVW box and the orientation from CMT1
    Given a CR3 file with a PRVW preview and orientation 8 in CMT1
    Then the decoded image is the PRVW JPEG turned 90° counter-clockwise

  @java:RawReaderTest.filesWithoutAPreviewOrDamagedOnesGiveNullNotAnError
  Scenario: Raws without a preview or damaged ones give nothing
    Then a DNG without an embedded JPEG decodes to nothing
    And a truncated CR2 decodes to nothing
    And an IFD loop decodes to nothing without hanging

  @java:RawReaderTest.exifOrientationOfPlainJpegs
  Scenario Outline: EXIF orientation of JPEGs
    Given a JPEG with EXIF orientation <o>
    Then its orientation is read as <o>
    Examples:
      | o |
      | 1 |
      | 3 |
      | 6 |
      | 8 |

  @new
  Scenario: Thumbnails of ordinary JPEGs follow their EXIF orientation
    Given a 60×40 JPEG with orientation 6
    Then its thumbnail is 40×60

  # ---- JPEG 2000 and Netpbm ----

  @java:ImageIoReaderTest.knowsTheExtensions
  Scenario: JPEG 2000 and Netpbm extensions
    Then "jp2, j2k, j2c, jpc, jpf, jpx" are JPEG 2000 extensions
    And "ppm, pgm, pbm, pnm" are Netpbm extensions

  @java:ImageIoReaderTest.readsJp2FilesAndBareCodestreams
  Scenario: JP2 files and bare codestreams
    Given the OpenJPEG test files "red-blue.jp2" and "red-blue.j2k"
    Then both decode to 120×80 images, red on the left and blue on the right

  @java:ImageIoReaderTest.bigImagesDecodeAStoredSmallerResolutionThenShrinkToTheLimit
  Scenario: Big JPEG 2000 images decode a smaller stored resolution
    Given the OpenJPEG test file "big.jp2"
    When I decode it with a limit of 100 px
    Then the smallest stored resolution at least 100 px was decoded
    And the image's longest side is 100 px

  @java:ImageIoReaderTest.shrinkingAveragesThePixelsUnderEachTargetPixel
  Scenario: Shrinking averages the pixels under each target pixel
    Given a 2×1 image of black and white
    When it is shrunk to 1×1
    Then the pixel is mid grey

  @java:ImageIoReaderTest.greyImagesKeepTheirValuesAt8And16Bits
  Scenario: Grey JPEG 2000 keeps its values
    Given the OpenJPEG test files "gray.jp2" and "gray16.jp2"
    Then their decoded grey values equal the stored ones (16-bit: the high byte), not brightened

  @java:ImageIoReaderTest.netpbmImagesInTheirBinaryTextGreyAndBitmapForms
  Scenario Outline: Netpbm forms
    Given a <form> Netpbm file with known pixels
    Then it decodes to exactly those pixels
    Examples:
      | form              |
      | P6 binary colour  |
      | P3 text colour    |
      | P5 binary grey    |
      | P4 binary bitmap  |
      | P6 16-bit colour  |

  @java:ImageIoReaderTest.netpbmTextBitmapsAndGreyAndDamagedFiles
  Scenario: Netpbm text bitmaps, grey and damaged files
    Then a P1 text bitmap with comments decodes with 1 as black
    And a P2 text grey file decodes with its max value applied
    And a Netpbm file with too few pixels decodes to nothing

  @java:ImageIoReaderTest.bigNetpbmImagesAreDecodedSmaller
  Scenario: Big Netpbm images are decoded smaller
    Given a 1000×500 P6 file
    When I decode it with a limit of 100 px
    Then the image is 100×50

  @java:ImageIoReaderTest.damagedOrOtherFilesGiveNullNotAnError
  Scenario: Damaged or other files give nothing
    Then a truncated JP2 decodes to nothing
    And a text file named ".jp2" decodes to nothing
    And a Netpbm header claiming 100000×100000 px decodes to nothing without allocating it

  @new
  Scenario: A decoder crash costs one picture, not the app
    Given a file that makes its decoder fail internally
    Then decoding it gives nothing and the app keeps running
