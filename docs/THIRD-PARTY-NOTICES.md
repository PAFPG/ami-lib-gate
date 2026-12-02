# Third-Party Notices

AmiLibGate's [MIT license](../LICENSE) does not replace the licenses of the
independently licensed components below. Original notices remain in the sources.

## Musashi

The bundled Motorola 680x0 emulator in `third_party/musashi/` is by Karl
Stenerud, distributed under the MIT license. Source:
<https://github.com/kstenerud/Musashi>.

Copyright (c) 1998-2001 Karl Stenerud

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.

## SoftFloat Release 2b

`third_party/musashi/softfloat/` is derived from John R. Hauser's SoftFloat
Release 2b, repackaged for MAME and included with Musashi. It is not covered
by AmiLibGate's MIT license. This distribution retains the source headers
and `softfloat/README.txt`, including the original notice and derivative-work
conditions reproduced below. Upstream:
<https://www.jhauser.us/arithmetic/SoftFloat.html>.

This C source file is part of the SoftFloat IEC/IEEE Floating-point Arithmetic
Package, Release 2b.

Written by John R. Hauser. This work was made possible in part by the
International Computer Science Institute, located at Suite 600, 1947 Center
Street, Berkeley, California 94704. Funding was partially provided by the
National Science Foundation under grant MIP-9311980. The original version
of this code was written as part of a project to build a fixed-point vector
processor in collaboration with the University of California at Berkeley,
overseen by Profs. Nelson Morgan and John Wawrzynek. More information
is available through the Web page `http://www.cs.berkeley.edu/~jhauser/arithmetic/SoftFloat.html`.

THIS SOFTWARE IS DISTRIBUTED AS IS, FOR FREE. Although reasonable effort has
been made to avoid it, THIS SOFTWARE MAY CONTAIN FAULTS THAT WILL AT TIMES
RESULT IN INCORRECT BEHAVIOR. USE OF THIS SOFTWARE IS RESTRICTED TO PERSONS
AND ORGANIZATIONS WHO CAN AND WILL TAKE FULL RESPONSIBILITY FOR ALL LOSSES,
COSTS, OR OTHER PROBLEMS THEY INCUR DUE TO THE SOFTWARE, AND WHO FURTHERMORE
EFFECTIVELY INDEMNIFY JOHN HAUSER AND THE INTERNATIONAL COMPUTER SCIENCE
INSTITUTE (possibly via similar legal warning) AGAINST ALL LOSSES, COSTS, OR
OTHER PROBLEMS INCURRED BY THEIR CUSTOMERS AND CLIENTS DUE TO THE SOFTWARE.

Derivative works are acceptable, even for commercial purposes, so long as
(1) the source code for the derivative work includes prominent notice that
the work is derivative, and (2) the source code includes prominent notice with
these four paragraphs for those parts of this code that are retained.

## Optional MEMWATCH

MEMWATCH 2.71 by Johan Lindh, copyright 1992-2003, is licensed under
GPL-2.0-or-later. It is not included in the source distribution or normal
release executables. The `src/memwatch.c` and `include/memwatch.h` placeholders
describe how to obtain it from <https://github.com/linkdata/memwatch>.
Only the optional `memwatch` build uses this dependency; redistribution of
such a build requires compliance with its GPL license.

## External Amiga Software

Amiga libraries, clients, packers, SDK archives, ROMs and sample disk images
are not included. XVS, XFD, XAD, XPK, FileID and Idm retain their respective
authors' licenses. Obtain them separately and follow each archive's terms.
Availability on Aminet or a freeware label does not imply unrestricted
redistribution rights. See [README.md](../README.md) for download and installation
instructions. No rights to those packages are granted by AmiLibGate's license.