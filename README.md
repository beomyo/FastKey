# FastKey

极简 Windows 快捷键启动器：维护「路径 + 快捷键」，按下快捷键启动对应程序。

- **单文件 50 KB**：纯 C + Win32 API，无 CRT、无运行库依赖，不安装直接运行
- **低内存**：常驻约 2.4 MB 私有内存
- **零 CPU 占用**：纯消息驱动（`WM_HOTKEY` / 托盘消息），无轮询
- **单实例**：重复启动不会抢占热键

## 使用

1. 运行 `FastKey.exe`，主界面点击「添加」
2. 填写名称，点「浏览…」选择程序（也可直接填写网址、文件夹、`.lnk` 快捷方式）
3. 点击热键框，直接按下组合键（如 `Ctrl+Alt+N`），点「添加」立即生效
4. 关闭主窗口只是收进托盘，快捷键继续生效；托盘右键可退出

支持可选字段：`Args`（启动参数）、`Dir`（起始目录）。路径支持环境变量（`%TEMP%`）和相对路径（相对 exe 所在目录）。

热键若被其他程序占用，条目仍会保存并弹窗提示，但不会生效。

## 配置

优先读取 exe 同目录的 `FastKey.ini`（便携模式）；若目录不可写则使用 `%APPDATA%\FastKey\FastKey.ini`。文件为 UTF-8，可手工编辑：

```ini
[1]
Name=记事本
Path=C:\Windows\System32\notepad.exe
Hotkey=Ctrl+Alt+N

[2]
Name=计算器
Path=C:\Windows\System32\calc.exe
Args=
Dir=
Hotkey=Ctrl+Alt+C
```

热键写法：`Ctrl+`、`Alt+`、`Shift+`、`Win+` 任意组合 + 主键（`A`–`Z`、`0`–`9`、`F1`–`F24`、`Space`、`Tab`、`Enter`、`Esc`、`Home`、`End`、`PgUp`、`PgDn`、`Insert`、`Delete`、方向键、`Num0`–`Num9` 等）。

首次运行会写入开机自启（`HKCU\Software\Microsoft\Windows\CurrentVersion\Run`），不需要可删除 `FastKey` 这个值。

命令行 `/add`：启动并直接打开「添加」对话框（已有实例时会转交给它）。

## 构建

需要 mingw-w64（gcc + windres）：

```sh
sh src/build.sh
```

产物输出到 `dist/FastKey.exe`。图标由 `src/make_icon.py`（Python + Pillow）生成，仓库已包含生成的 `app.ico`。

## 目录

```
src/fastkey.c      全部源码
src/app.rc         图标 / 清单 / 版本信息资源
src/app.manifest   Per-Monitor V2 DPI、Common Controls 6
src/build.sh       构建脚本
dist/FastKey.exe   已编译成品
```
