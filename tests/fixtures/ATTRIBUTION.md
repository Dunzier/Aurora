# Test fixture attribution

## PngSuite (`pngsuite/`)

`basn*.png`, `tbwn3p08.png`, `tbrn2c08.png`, `f0*n2c08.png`, `basn0g16.png`,
and `basi0g08.png` are from PngSuite 2017jul19 by Willem van Schaik. They are
used unchanged under the permission notice in `pngsuite/PngSuite.LICENSE`:

> Permission to use, copy, modify and distribute these images for any purpose
> and without fee is hereby granted. (c) Willem van Schaik, 1996, 2011

The decoder also verifies generated fixtures in the same directory:

- `idat-split.png` — a PngSuite image re-chunked with two consecutive IDAT
  chunks,
- `unknown-critical.png` — an unsupported critical chunk inserted before IEND,
- `grayscale-trns.png` — a tRNS chunk inserted into a grayscale image,
- `bad-crc.png` — one IDAT byte corrupted without updating its CRC,
- `truncated.png` — a PngSuite image cut in half.

## libjpeg-turbo test images (`jpeg/`)

`testorig.jpg`, `testimgint.jpg`, and `testimgari.jpg` come from the
libjpeg-turbo `testimages` directory and are covered by `jpeg/LICENSE.txt`.
`testimgari.jpg` is the arithmetic-coded negative test.

## Generated JPEG fixtures (`jpeg/`)

`baseline-420.jpg`, `baseline-422.jpg`, `baseline-444.jpg`,
`restart-420.jpg`, `grayscale.jpg`, `progressive-444.jpg`, `cmyk.jpg`,
`twelve-bit.jpg`, `sixteen-bit-dqt.jpg`, `sof1.jpg`, and `truncated.jpg` were
generated for Aurora's decoder tests with Pillow and hand-edited for the
negative cases. They are covered by the repository's MIT licence.

## Vendor licences

- `pngsuite/PngSuite.LICENSE`, `pngsuite/PngSuite.README`
- `jpeg/LICENSE.txt`
