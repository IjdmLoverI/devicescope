# Third-party software

DeviceScope itself is under the MIT licence (`LICENSE`). It uses the libraries below. Their licence
texts are in `licenses/`, also inside the Windows package.

| Library | Version | Licence | How it is used |
| --- | --- | --- | --- |
| [Qt](https://www.qt.io): Core, Gui, Widgets, Network, Sql, Serial Port | 6.8.3 | LGPL 3.0 (`LGPL-3.0.txt`, `GPL-3.0.txt`) | Linked dynamically, not changed |
| [SQLite](https://sqlite.org) | inside the Qt SQL plugin | Public domain | Recordings |
| [nlohmann/json](https://github.com/nlohmann/json) | 3.12.0 | MIT | Packet descriptions, web view |
| [cpp-httplib](https://github.com/yhirose/cpp-httplib) | 0.72.0 | MIT | Web view |
| [libxlsxwriter](https://github.com/jmcnamara/libxlsxwriter) with minizip and emyg_dtoa | 1.2.5 | BSD 2-Clause, zlib, MIT | Export to .xlsx |
| [zlib](https://zlib.net) | 1.4 | zlib | Export to .xlsx |
| Microsoft Visual C++ runtime: `msvcp140*.dll`, `vcruntime140*.dll` | from Visual Studio 2022 | [Microsoft licence terms](https://visualstudio.microsoft.com/license-terms/), files that may be passed on with a program | Only in the Windows package, not changed |

## Qt

- Only modules that Qt offers under the LGPL are used. Checked on 22 December 2026 in the Qt 6.8
  documentation of every module. Qt Charts, Qt Graphs, Qt Data Visualization and Qt HTTP Server are
  under the GPL in the open-source edition, so the graph and the web view do not use them.
- The Qt libraries are separate `.dll` or `.so` files. You may replace them with your own build of
  Qt 6.8.
- The source code of this Qt version:
  <https://download.qt.io/archive/qt/6.8/6.8.3/submodules/> (`qtbase`, `qtserialport`,
  `qttranslations`).
- Why 6.8.3 and not a newer one: 6.8 is a line with long-term support, and 6.8.3 is its last version with
  ready packages for everybody. Qt publishes [known vulnerabilities](https://wiki.qt.io/List_of_known_vulnerabilities_in_Qt_products),
  and some of them, like some of SQLite inside it, are fixed only in later versions. Checked on
  23 December 2026: they are in parts that this program does not use. It makes no HTTP or TLS
  connections through Qt, opens no images, SVG or XML from outside, and runs only its own SQL.
- Qt contains parts of other authors under permissive licences. Their texts are in
  `licenses/qt-third-party.txt`, taken from the source code of this Qt version. The Windows package
  also has the lists that Qt ships (`licenses/qtbase-6.8.3.spdx` and others).

## Left out on purpose

libxlsxwriter can use a temporary file helper under the Mozilla Public License and an MD5 routine.
Both are switched off in `cmake/Dependencies.cmake`.

Tests also use Qt Test (LGPL 3.0). It is not part of the package.
