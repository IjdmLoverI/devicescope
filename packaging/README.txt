DeviceScope

It needs Windows 10 (version 1809) or newer, 64-bit.

1. Unzip the whole folder.
2. Run devicescope.exe.
3. Press "Start demo". No device is needed.

Nothing is installed. Settings and recordings are kept in %LOCALAPPDATA%\DeviceScope.
To keep them next to the program, start it like this:

    devicescope.exe --data-dir data

The folder "formats" has three examples of packet descriptions. Copy one and change it for your
device, then choose it in "Connect..." with "Open file...".

Windows may ask to let the program through the firewall when you turn on the web view for the local
network or listen for UDP packets. The answer can need an administrator.

The Qt libraries in this folder are used under the LGPL 3 and can be replaced by your own build of
the same version. See the folder "licenses".

Source code: https://github.com/IjdmLoverI/devicescope

---

Потрібна 64-бітна Windows 10 (версія 1809) або новіша.

1. Розпакуйте всю теку.
2. Запустіть devicescope.exe.
3. Натисніть "Запустити демо". Пристрій не потрібен.

Windows може запитати, чи пропускати програму через брандмауер, коли ви вмикаєте вебперегляд для
локальної мережі або слухаєте UDP. Для дозволу може знадобитися адміністратор.
