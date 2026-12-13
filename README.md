# P4CAN-Xiaote · 小特圆形仪表盘

把特斯拉 CAN 接收任务已有的车辆数据，通过低功耗蓝牙（BLE）同步到小特圆形仪表盘。模块只接收宿主传入的 CAN 帧，所有显示数据都发往表盘。

这里提供源码、网页和离车示例，不含主机固件、OTA 包或 iOS 应用。**请勿将示例当作原车载主机的升级包。**

[离车示例](examples/DisplayBridge/DisplayBridge.ino) · [接入接口](src/Xiaote.h) · [信号和协议说明](docs/protocol.md) · [MIT 许可](LICENSE)

## 支持的功能

**0.10.0 加快了车速数字和动力／回收条的更新。** 在 D 或 R 挡，车辆数据齐全且车速或功率条发生变化时，两次蓝牙发送最短可间隔 60 ms。两项数值都稳定时，仍按 200 ms 间隔发送。其他状态和两项自检保持原有节奏。

升级时请重新执行 `make panel` 并编译宿主程序。详见[发送时序与回放测试](docs/protocol.md#发送时序与回放测试)。

| 功能 | 使用方式 |
| --- | --- |
| 多表盘选择 | 扫描附近的 `XiaoteScreen_` 设备，按名称、地址和信号强度选择一只绑定。配置断电保留，有有效车辆数据时自动重连。 |
| 行驶数据 | 车速、挡位、电量、续航、总里程、车外温度和道路限速。 |
| 限速诊断 | 查看车速、采用限速、已发限速和信号来源。展开后可区分未收到、已过期、无效或单位未确认。 |
| 功率条 | 白色表示动力输出，绿色表示动能回收。根据后电机和可选的前电机功率更新，与车速同帧发送。停车或后电机信号失效时归零。 |
| 状态指示 | 四门、左右转向灯、示宽灯、近光灯、远光灯、自动远光、驻车保持、左右盲区、辅助驾驶及握持提醒。 |
| 北京时间 | 根据车辆 UTC 时间和表盘自身的 GMT 设置校准，支持 GMT−12 到 GMT+12 的整数时区。 |
| 亮度 | 默认跟随车机。手动亮度可调 5%～100%，也用作自动模式下车机信号失效时的备用值。 |
| 仪表自检 | 6 秒内依次显示白色动力条、绿色回收条和指示灯。此项自检不触发超速提示。 |
| 超速自检 | 模拟限速 60 km/h，车速从 45 升到 85，再降回 45。中间 8 秒观察底光，车门和握方向盘提示不会遮挡数字。 |

实际可见的图标取决于表盘固件和车辆提供的信号。请以车辆原有显示为准。过期或缺失的状态可能不显示，不能据此判断车辆状态正常。

## 离车试用

示例面向配有兼容 **ESP-Hosted** 无线协处理器的 ESP32-P4 开发板。需要 Arduino-ESP32、NimBLE Central/Observer、Wi-Fi 和 NVS。先确认开发板和协处理器的连接配置与所选板型相符。

1. 克隆仓库，在根目录执行 `make panel`，将网页嵌入示例。也可以直接运行 `python3 tools/embed_panel.py`。
2. 用 Arduino IDE 或 Arduino CLI 编译示例。下面的配置针对 ESP32-P4 芯片修订版 v3.0 及以上、32 MB Flash 和 Arduino-ESP32 3.3.12，其他开发板请按实际配置选择。
3. 在独立测试板上运行示例，用 115200 波特率打开串口。每次启动都会输出新的随机密码和网页地址。
4. 连接测试板的 `Xiaote-Display` 热点，打开串口显示的 `/xiaote` 地址。登录用户名为 `xiaote`，密码与本次热点密码相同。示例使用 HTTP，仅用于隔离的本地测试网络。
5. 给表盘通电，断开原盒子，点击“扫描表盘”。约 8 秒后选择设备并绑定。看到蓝牙已连接后，可调节亮度或选择「仪表自检」「超速自检」。两项自检的模拟数据只发往表盘。

```sh
git clone https://github.com/wangliusen/P4CAN-Xiaote.git
cd P4CAN-Xiaote
make panel
arduino-cli compile --library . \
  --fqbn esp32:esp32:esp32p4:ChipVariant=postv3,FlashSize=32M,PartitionScheme=app5M_fat24M_32MB \
  examples/DisplayBridge
```

离车示例不启动 CAN 驱动。没有车辆数据时，绑定、测试连接和保存亮度会开启约两分钟的连接窗口。窗口结束后可再次点击“测试连接”。时间校准、跟随车机亮度和实时功率显示需要相应的车辆信号。

## 接入现有项目

完整调用顺序可参考 [DisplayBridge.ino](examples/DisplayBridge/DisplayBridge.ino)。接口声明见 [Xiaote.h](src/Xiaote.h)。

1. NVS 初始化后调用一次 `xiaote::begin(otherConnections)`，检查返回值。回调返回宿主当前占用的 BLE 连接数，排除小特表盘。它在工作任务中运行，必须线程安全、无阻塞。示例没有其他 BLE 服务，因此返回 0。
2. 宿主完成 NimBLE 初始化后调用 `xiaote::onHostReady()`。每次关闭或重置蓝牙前调用 `xiaote::beforeHostStop()`，重新就绪后再通知模块。
3. 在已有的 CAN 接收任务中把标准数据帧传给模块。总线编号为 0、1 或 2。模块立即复制数据，不保留传入的指针。返回 `false` 代表忽略或队列已满。请勿从中断处理程序调用。
4. 如需网页，先生成并引入 `Panel.generated.h`，在启动 WebServer 前调用 `xiaote::registerWeb(server, authorize, xiaotePage)`。宿主需在 `authorize` 中验证每次请求。省略第三个参数可只注册 API。

```cpp
#include <Xiaote.h>

// 在宿主已有的接收任务中调用，原有处理逻辑可继续使用这帧数据。
void onCanRx(uint8_t bus, uint32_t id, const uint8_t *bytes, size_t length,
             bool extended, bool remote) {
  xiaote::observeCan(bus, id, bytes, length, extended, remote);
}
```

如果宿主设置了 CAN 接收过滤器，请按需放行以下信号。

- [道路限速](docs/protocol.md#道路限速)使用 `0x3D9`、`0x238` 和 `0x399`。保留各帧的实际总线编号，融合限速需要同一总线上的有效地图单位。
- [功率条](docs/protocol.md#动力和动能回收)使用后电机的 `0x266` 和可选的前电机 `0x2E5`，还需要有效车速和挡位。缺少功率或限速信号时，其他显示功能仍可使用。

模块允许与一条宿主 BLE 连接共用蓝牙。宿主已占用两条连接时，模块让出表盘连接。宿主主动扫描或发起新连接前，可在普通任务中调用 `xiaote::yieldBluetooth(false)` 或 `xiaote::yieldBluetooth(true)`，后者也会断开表盘。请勿在 GAP 回调内调用。

## 验证

```sh
make test                      # C++17，无需开发板
make panel                     # 生成示例所需的网页头文件
```

可选的 Python 测试通过合成数据和模拟设备接口运行。

```sh
python3 -m venv .venv
. .venv/bin/activate
python -m pip install cantools playwright
python -m playwright install chromium
python tests/check_dbc.py
python tests/check_panel.py
```

- [车速与功率回放](tests/test_xiaote_motion.cpp)覆盖加速、动能回收、匀速、换挡、信号失效和写入失败。在 2.4 秒的连续变化阶段，蓝牙发送次数从 12 次增至 40 次。实际显示延迟还取决于车辆信号、蓝牙传输和表盘绘制，尚未实车测量。
- 其他 C++ 测试覆盖三路限速的优先级、单位冲突、过期清零、两项自检、2,048 种功率输入、双电机合并、断线重连和时间换算。另有 23 组模拟数据与 DBC 核对，手机网页测试覆盖新旧接口、诊断、绑定、自检和设置。
- P4 主机离车测试中，实表在模拟车速 85 km/h 时亮起红色底光，回到 45 km/h 时熄灭。另一项自检已确认白色动力条和绿色回收条。底光是否闪烁取决于表盘固件。
- 本仓库的独立示例已用 Arduino-ESP32 3.3.12 的 ESP32-P4 工具链编译并链接，尚未单独上板。实车限速与车机是否一致、功率信号及显示比例仍需对照。

## 许可与致谢

本模块采用 [MIT License](LICENSE)，版权归 wangliusen 所有。车型信号定义参考 Josh Wardell 的 [model3dbc](https://github.com/joshwardell/model3dbc)，测试所用 [DBC 节选](third_party/model3dbc/model3-status.dbc) 保留[原始 MIT 许可与署名](third_party/model3dbc/LICENSE)。

本项目为独立开发的兼容模块，与特斯拉、小特或 P4can-No-Reboot 原作者无官方隶属关系。
