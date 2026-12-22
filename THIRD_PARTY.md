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

## Qt

- Only modules that Qt offers under the LGPL are used. Checked on 22 December 2026 in the Qt 6.8
  documentation of every module. Qt Charts, Qt Graphs, Qt Data Visualization and Qt HTTP Server are
  under the GPL in the open-source edition, so the graph and the web view do not use them.
- The Qt libraries are separate `.dll` or `.so` files. You may replace them with your own build of
  Qt 6.8.
- The source code of this Qt version:
  <https://download.qt.io/archive/qt/6.8/6.8.3/submodules/> (`qtbase`, `qtserialport`,
  `qttranslations`).
- Qt contains parts of other authors under permissive licences. The Windows package has the list
  that Qt ships (`licenses/qtbase-6.8.3.spdx`); the same list with texts is in the
  [Qt documentation](https://doc.qt.io/qt-6.8/licenses-used-in-qt.html).

## Left out on purpose

libxlsxwriter can use a temporary file helper under the Mozilla Public License and an MD5 routine.
Both are switched off in `cmake/Dependencies.cmake`.

Tests also use Qt Test (LGPL 3.0). It is not part of the package.
