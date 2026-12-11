# DataRelay

TrafficMonitor 的 HTTP / JSON 插件。给它一个接口，用显示模板把结果画到任务栏上。每个项目有自己的地址、方法、请求头、Body、间隔和超时。

```
电量:$.battery.level%  状态:$.status     ->     电量:76%  状态:OK
真人: $( $.a - $.b )                    ->     真人: 4068
```

## 来源

DataRelay 基于 [TMFetchPlugin](https://github.com/bestK/TMFetchPlugin)（bestK，MIT）。原项目已不再更新。这个版本保留了它的抓取和显示模板，并修过运行中的问题，另外加上了请求时间函数、运行时段、模板四则运算和 cURL 导入。

## 功能

- 显示模板里直接写字，用 `$.路径` 代入 JSON 字段。`$$` 输出一个 `$`，`${$.路径}` 仍可用。
- `$( )` 做加减乘除，里面可以写数字和 `$.路径`。路径缺失、不是数字或除以零时，整个表达式显示为 `--`。
- 模板里的 `\n` 会分成多行绘制。单行仍走 TrafficMonitor 自己的绘制，跟随它的字体和颜色。
- JSON 路径支持 `.key`、`['key']`、`[N]`（可用负数，如 `[-1]`）和 `..key`。
- URL、请求头和 Body 在发送前展开 `{{ }}`。函数写错或括号不配对时不发请求，任务栏显示 `表达式错误:`。
- 时区留空表示本机时区，也可以写 `local`、`Z`、`UTC`、`+08:00`、`+0800`、`+08`。
- 运行时段写成 `08:00-18:00`，结束时刻不包含在内，`24:00` 只能做结束。开始大于结束表示跨夜。时段外不发请求，任务栏保留模板文字，数值换成 `--`，例如 `访客: 20` 变成 `访客: --`。留空表示全天。
- 可以从 cURL 命令填入方法、URL、请求头和 Body。只解析，不执行。
- 用 WinHTTP 发 HTTP / HTTPS，走系统代理，没有额外运行库。请求在后台线程里串行执行。
- 编辑已有项目会马上生效。新增、删除和排序要重启 TrafficMonitor 后才会反映到任务栏。

### 请求时间函数

这些函数只出现在 URL、请求头和 Body 里，显示模板不展开它们。

| 函数 | 结果 |
| --- | --- |
| `now()` | 当前时刻 |
| `start_of_day()` | 当天 00:00:00.000 |
| `end_of_day()` | 当天 23:59:59.999 |
| `add_days(t, n)` | 在时刻 `t` 上加减整天 |
| `utc(t)` | `2026-12-07T16:00:00.000Z` 这种 UTC 时间 |
| `unix_ms(t)` | 毫秒时间戳 |
| `unix_s(t)` | 秒时间戳 |

单独写出的时间默认按 `utc()` 格式化。在 UTC+8 的中午，当天起止是：

```
{{utc(start_of_day())}}    ->    2026-12-07T16:00:00.000Z
{{utc(end_of_day())}}      ->    2026-12-08T15:59:59.999Z
```

## 安装

把 `DataRelay.dll` 放进 TrafficMonitor 的 `plugins/` 目录，重启。到 **选项 → 插件管理 → DataRelay → 配置** 里添加项目。

官方 TrafficMonitor 通常是 32 位，本仓库默认编出来的是 64 位。位数不一致时会报「不是有效的 Win32 程序」。同一个目录里不要同时留下旧的 `TMFetchPlugin.dll`。

```pwsh
$b = [IO.File]::ReadAllBytes("path\to\TrafficMonitor.exe")
$o = [BitConverter]::ToInt32($b, 60)
switch ([BitConverter]::ToUInt16($b, $o + 4)) {
    0x14c { "x86 (Win32)" }; 0x8664 { "x64" }
}
```

配置文件是插件目录下的 `DataRelay.ini`。从旧版升级时，把原来的 `TMFetchPlugin.ini` 改成这个名字再启动。若启动时这个文件还不存在，插件会写一份示例配置。

## 编译

需要 Windows 和 C++17。推荐 MSVC。

```pwsh
# 32 位，对应官方 TrafficMonitor
cmake -A Win32 -B build
cmake --build build --config Release

# 64 位
cmake -A x64 -B build64
cmake --build build64 --config Release
```

第一次配置会下载 [`nlohmann/json`](https://github.com/nlohmann/json) v3.11.3，以及 [Scintilla](https://www.scintilla.org/) 5.5.7。这两份依赖不在仓库里。64 位产物是 `build64/Release/DataRelay.dll`。

## 配置

设置窗口里可以改全部字段。Body 是 JSON 时可以按「格式化」排版。测试按钮会忽略运行时段，直接发一次请求。

```ini
[Plugin]
Interval=10000
ItemCount=1

[Item0]
Name=BTC Price
Id=tmfetch_btc
URL=https://api.coingecko.com/api/v3/simple/price?ids=bitcoin&vs_currencies=usd
Method=GET
Headers=Accept: application/json
JsonPath=BTC: $$$.bitcoin.usd
Interval=30000
Timeout=8000
TimeZone=+08:00
ActiveHours=08:00-18:00
Body=
```

`Interval` 和 `Timeout` 的单位是毫秒。项目的 `Interval` 为 0 时使用 `[Plugin]` 里的默认间隔。请求头也可以拆成 `Header1`、`Header2`。多行示例见 [`examples/DataRelay.ini`](examples/DataRelay.ini)，使用时保存为插件目录下的 `DataRelay.ini`。

### 显示模板

`JsonPath` 是唯一的显示格式。取不到的路径显示为 `--`。模板为空时，任务栏显示响应正文。

| 模板 | 显示 |
| --- | --- |
| `BTC: $$$.bitcoin.usd` | `BTC: $65432.5` |
| `电量:$.battery.level%  状态:$.status` | `电量:76%  状态:OK` |
| `真人: $( $.sessions.total - $.sessions.bot )` | `真人: 4068` |
| `电量:$.soc%\nF:$.front.psi R:$.rear.psi` | 第一行 `电量:76%`，第二行 `F:230 R:240` |
| `${$.bitcoin.usd}` | `65432.5` |

## 说明

- 删除项目只会停用它。TrafficMonitor 缓存着 `IPluginItem*`，运行中不能销毁这些对象。
- 名称和 ID 在创建后保持不变。调整顺序要重启后才反映到任务栏。

## 许可

本仓库代码 [MIT](LICENSE)。

`include/PluginInterface.h` 来自 TrafficMonitor，Copyright Zhong Yang。编辑框用的 Scintilla 是 Neil Hodgson 的，许可证在下载后的 `scintilla/License.txt`。
