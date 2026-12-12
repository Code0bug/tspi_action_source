# 泰山派运动相机 MP4 内嵌 IMU 方案（Gyroflow）

> 设计方案，尚未实施。基于应用仓库 `da76f60`、本机 Buildroot SDK 的 FFmpeg 4.1.3 和 Gyroflow v1.7.1 的解析器源码分析。板端录像和 Gyroflow 导入效果待验证。

## 一、目标与选型

录像结束后，用户只需将一个 MP4 文件拖入 Gyroflow，就能看到陀螺仪和加速度计数据，无需另行加载 TXT、CSV 或 GCSV。板端相册仍可播放原有的 H.264 视频和 AAC 音频。

采用 **MP4 定时元数据轨道 `gpmd` + 标准 GPMF 载荷**。沿用现有 FFmpeg 和单线程封装流程，第一版只处理六轴 IMU。采样、获取时间戳和传感器标定由采集端提供，本文从接收带时间戳的样本开始。

| 层次 | 设计选择 | 兼容性依据 |
| --- | --- | --- |
| MP4 封装 | 增加一条独立的 `meta` 轨，样本描述为 `gpmd` | [FFmpeg 4.1.3 的 MP4 标签表](https://github.com/FFmpeg/FFmpeg/blob/n4.1.3/libavformat/movenc.c#L6754-L6786) 已支持 `AV_CODEC_ID_BIN_DATA` 与 `gpmd`，任意自定义 FourCC 会受到校验限制。 |
| 文件识别 | 保留 `handler_name = GoPro MET`，设备名写在 `DVNM` | [Gyroflow v1.7.1 依赖的解析器](https://github.com/gyroflow/gyroflow/blob/v1.7.1/src/core/Cargo.toml#L13) 可通过 [GoPro MET 标识](https://github.com/AdrianEddy/telemetry-parser/blob/7ab3b3d81b0def1ad849d3870470e2cb5bf89321/src/gopro/mod.rs#L91-L116) 识别文件。 |
| 样本解析 | 每包以 `DEVC` 开头，用两个 `STRM` 分别存放 `GYRO` 和 `ACCL` | [解析器字段映射](https://github.com/AdrianEddy/telemetry-parser/blob/7ab3b3d81b0def1ad849d3870470e2cb5bf89321/src/gopro/klv.rs#L159-L190) 将这两个字段识别为陀螺仪和加速度计。只写私有字段 `TImu` 或原始结构体无法产生对应曲线。 |

本阶段以 Gyroflow 能读出正确的运动数据为验收目标。实际防抖效果还取决于镜头标定、画面与 IMU 的同步、传感器安装方向和滚动快门参数。保留泰山派的真实设备信息，不套用 GoPro 的型号和镜头配置。

## 二、接入现有录像链路

```text
VideoManager ── Video ─┐
AudioManager ── Audio ─┼── mux_queue ── Mp4Manager::muxRun() ── MP4
ImuManager   ── Imu ───┘                    ├── H.264
  └── imuQueue → 按时间分批                  ├── AAC
                                            └── GpmfWriter → gpmd
```

所有 FFmpeg 写入都留在 `muxRun()`。建议让 IMU 线程先提交一批带原始时间戳的样本，封装线程确定视频起点并裁剪首批数据后，再调用独立的 `GpmfWriter` 序列化。这样无需拆开已经生成的 GPMF 包来删除录像开始前的样本。

| 模块 | 现状与拟议改动 |
| --- | --- |
| [ImuManager](../media-service/imu_manager.cpp) | 在 `record_imu_data()` 中把逐行写 TXT 改为分批投递。由 `MediaManager` 注入投递回调或队列引用。打包和写盘均在普通线程执行。 |
| [MuxJob](../media-service/mp4_manager.h) | 增加 `MuxJobType::Imu`，消息持有样本批次，移动入队。每条样本包含采集时间和六轴值，批次带采样配置或引用本次录像固定的配置。 |
| 拟新增 `media-service/utils/gpmf_writer.{h,cpp}` | 负责 KLV 编码、字节序、对齐、字段长度和计数，输入样本与传感器配置，输出一包完整的 GPMF 字节。将源文件加入 [构建列表](../media-service/CMakeLists.txt)。 |
| [Mp4Manager](../media-service/mp4_manager.cpp) | 增加建轨、处理 IMU 消息和写包逻辑。持有数据轨索引、视频起点、待写批次和上次 DTS。现有 `demuxMp4()` 会跳过音视频以外的包。 |
| [MediaManager](../media-service/media_manager.cpp) | 协调录制启停、异常退出和每次录像的状态重置。确认所有生产者停止投递后再关闭封装线程。 |

第一版可按 [GoPro GPMF 规范](https://github.com/gopro/gpmf-parser#klv-design) 实现精简写入器，或在同一接口后接入 [gpmf-write](https://github.com/gopro/gpmf-write)。无需为此修改 UI、HAL、IPC 或 BSP。

## 三、GPMF 包格式

一个 MP4 数据样本对应一个完整的 GPMF 包。建议以 100 ms 为初始打包周期，按采集时间分批。以 1000 Hz 为例，每秒约 10 个包，每包约 100 组六轴数据。实际频率由采集端提供，样本数按实填写。

```text
DEVC
├── DVID = 1
├── DVNM = TSPI
├── STRM
│   ├── STNM = Gyroscope
│   ├── TSMP, STMP
│   ├── SIUN = rad/s, SCAL
│   ├── ORIN, ORIO（按实际安装方向选用）
│   └── GYRO = 三轴角速度样本数组
└── STRM
    ├── STNM = Accelerometer
    ├── TSMP, STMP
    ├── SIUN = m/s², SCAL
    ├── ORIN, ORIO（按实际安装方向选用）
    └── ACCL = 三轴加速度样本数组
```

**每个 `STRM` 中的最后一项必须是对应的 `GYRO` 或 `ACCL`。** [解析器以容器的最后一个 KLV 键决定分组](https://github.com/AdrianEddy/telemetry-parser/blob/7ab3b3d81b0def1ad849d3870470e2cb5bf89321/src/gopro/mod.rs#L315-L325)。附加说明和时间字段都应排在样本数组之前。

### 3.1 字节布局

每个 KLV 的头部占 8 字节，依次写入 4 字节键、1 字节类型、1 字节单条大小和 2 字节重复次数。多字节数值使用大端序。有效载荷长度为单条大小乘以重复次数，末尾补零到 4 字节边界。当前字段长度不含自己的补齐字节，父容器长度包含所有子字段的头部和补齐字节。

| 字段 | 类型 | 单条字节数 × 次数 | 约定 |
| --- | --- | --- | --- |
| `DEVC`、`STRM` | `0x00` | `1 × 子字段总字节数` | 本方案按字节计数，单个容器内容超过 65535 字节时提前分包。 |
| `DVID`、`TSMP` | `L` | `4 × 1` | 无符号 32 位整数。`TSMP` 分传感器累计本次录像已交付的样本数，含本包。 |
| `DVNM`、`STNM`、`SIUN` | `c` | `字符串字节数 × 1` | 陀螺仪写 `rad/s`。加速度写 `m/s²`，按 [SIUN 编码](https://github.com/gopro/gpmf-parser#standard-units-for-physical-properties-supported-by-siun) 使用 `6D 2F 73 B2`。 |
| `STMP` | `J` | `8 × 1` | 无符号 64 位整数，记录该传感器本包首个样本在采集时钟上的微秒时间。 |
| `SCAL` | `s` 或 `f` | `2 × 1` 或 `4 × 1` | 非零除数。整数比例用有符号 16 位，非整数比例可用 32 位浮点数。 |
| `ORIN`、`ORIO` | `c` | `3 × 1` | 输入和输出轴方向。若由采集端统一转换到约定的相机坐标系，避免重复变换。 |
| `GYRO`、`ACCL` | `s` | `6 × N` | 每条为连续的三个有符号 16 位数，N 为该传感器本包实际样本数。 |

例如 100 组三轴 `int16` 陀螺仪数据的头部为 `47 59 52 4F 73 06 00 64`，随后是 600 字节样本。若只有 99 组，载荷为 594 字节，末尾补 2 字节。不要直接复制 C++ 结构体的内存，也不要把时间戳拼成第四个轴。

### 3.2 数值和方向

按 `物理量 = 写入值 / SCAL` 计算。两个传感器分别设置比例，结合真实量程和采集端输出单位确定。若直接写原始计数，陀螺仪比例应为每 rad/s 的计数，加速度计比例应为每 m/s² 的计数。[Gyroflow 的单位处理](https://github.com/AdrianEddy/telemetry-parser/blob/7ab3b3d81b0def1ad849d3870470e2cb5bf89321/src/util.rs#L873-L896) 会把标有 `rad/s` 的数值换算为度每秒。

轴向可在写入前统一，或通过 [ORIN 和 ORIO](https://github.com/AdrianEddy/telemetry-parser/blob/7ab3b3d81b0def1ad849d3870470e2cb5bf89321/src/gopro/mod.rs#L352-L383) 成对描述。用相机绕三个独立轴的已知运动确定轴序和正负号，不直接照搬其他相机的排列。

## 四、MP4 写入与时间对齐

### 4.1 创建数据轨

在 `Mp4Manager::addSpsPpsAndWriteHeader()` 中，视频轨配置完成后、调用 `avformat_write_header()` 前，通过 `avformat_new_stream()` 创建数据轨。保存返回的 `AVStream::index`，不要假设轨道编号固定。无需额外的编码器。

| 参数 | 设置 |
| --- | --- |
| `codecpar->codec_type` | `AVMEDIA_TYPE_DATA` |
| `codecpar->codec_id` | `AV_CODEC_ID_BIN_DATA` |
| `codecpar->codec_tag` | `MKTAG('g','p','m','d')` |
| `time_base` | 请求 `{1, 1000000}`，写头后读取实际值 |
| `handler_name` | 保留 [FFmpeg 默认的 GoPro MET](https://github.com/FFmpeg/FFmpeg/blob/n4.1.3/libavformat/movenc.c#L2616-L2632) |

### 4.2 两层时间信息

- **MP4 包时间**负责把整批数据定位到视频时间轴。使用现有 `writeVideoToMp4()` 的 `m_videoPtsBaseUs` 作为零点。采集端需提供与视频同源或已映射到同一时钟的微秒时间。首版丢弃早于该零点的样本，保留首个有效样本相对视频的真实延迟。
- **GPMF 的 STMP** 记录各传感器本包首样本的采集时间。保留同一时钟上的原始数值，两路传感器不要各自归零。[解析器根据包间时间和样本数估算采样周期](https://github.com/AdrianEddy/telemetry-parser/blob/7ab3b3d81b0def1ad849d3870470e2cb5bf89321/src/gopro/mod.rs#L470-L551)，无法通过自定义逐样本时间字段还原任意采样抖动。

以下模拟数据假设视频起点为 1,000,000 µs，两路同步采样，采样率为 1000 Hz，第一组样本晚于视频 5 ms。

| 包 | STMP（µs） | 每路样本数 | 每路 TSMP | PTS = DTS（µs） | duration（µs） |
| --- | ---: | ---: | ---: | ---: | ---: |
| 0 | 1,005,000 | 100 | 100 | 5,000 | 100,000 |
| 1 | 1,105,000 | 100 | 200 | 105,000 | 100,000 |
| 2，尾包 | 1,205,000 | 35 | 235 | 205,000 | 35,000 |

写包时按以下顺序处理。

1. 取本包最早的有效样本时间，减去视频起点得到 `ptsUs`。先比较起点再做减法，避免无符号下溢。对时间回退或重复的异常批次记日志并处理，保证同一轨道 DTS 递增。
2. 正常连续采样时，可暂存一包，用下一包起点减当前包起点得到时长。尾包按末样本时间加一个采样周期估计结束时间，结合录像结束时间裁剪。遇到丢样或长时间中断应记录缺口，不能靠补造数据维持样本数。
3. 将完整 GPMF 包写入 `AVPacket`，设置数据轨索引、`pts = dts = ptsUs`、实际 `duration`、`AV_PKT_FLAG_KEY` 和 `pos = -1`。以 `av_packet_rescale_ts()` 从微秒换算到写头后的轨道时间基。
4. 由 `muxRun()` 调用 `av_interleaved_write_frame()`，检查返回值，按 FFmpeg 的包所有权规则释放资源。数据包无需与视频逐帧配对。

## 五、录像启停和异常处理

| 阶段 | 处理方式 |
| --- | --- |
| 开始录像 | 先让 `VideoManager::startRecord()` 投递 `Open`，再允许 IMU 批次入队。每次录像清空待写批次、计数、轨道索引和上一包时间。 |
| 等待首帧 | 当前代码收到 SPS/PPS 后才写文件头，视频时间零点还要等首个有效视频帧。两个条件均满足后再处理暂存数据。建议初始缓存上限为 1 秒样本，超限丢弃最旧批次并统计。 |
| IMU 不可用 | 写头前已知不可用时只建音视频轨。写头后若 IMU 中断，保留已建轨道，继续写音视频。根据打包周期和编码延迟设置有限的正值 [max_interleave_delta](https://github.com/FFmpeg/FFmpeg/blob/n4.1.3/libavformat/avformat.h)，实测内存和写入延迟。 |
| 正常停录 | 当前 `MediaManager::run()` 先调用 `mp4_.stopMux()`，再调用 `imu_.stopRecord()`。接入数据轨后应先停止各路投递，排空 IMU 队列并送出不足一包的样本，等待生产线程退出或确认停止，再投递 `Close`。 |
| 收尾 | `muxRun()` 消费完 `Close` 前的消息，写入暂存尾包，刷新 AAC 编码器，最后调用 `av_write_trailer()`。服务退出时复用相同收尾逻辑。 |
| 写入失败 | 区分 IMU 数据无效与 MP4 写入失败。前者可丢弃异常批次并告警。后者需进入录像错误处理，记录 FFmpeg 错误，不能把损坏的文件报告为保存成功。 |

现有 [SafeQueue](../media-service/utils/safe_queue.h) 没有容量限制。首帧缓存和生产端积压应分别控制。长时间录像时记录队列深度、丢弃样本数和写入延迟，避免磁盘变慢时 IMU 批次无限堆积。

## 六、验证与验收

### 6.1 先用模拟数据验证封装

使用已知采样率、数值和方向的模拟样本，先测静止段，再依次让单轴产生正负角速度。建议第一轮以 1000 Hz 连续生成 10 秒，每路应有 10,000 个样本。另用第四节的 235 组数据检查首包偏移和尾包。

例如陀螺仪某轴写入 1000，`SCAL = 1000`，`SIUN = rad/s`，应得到 1 rad/s，约 57.3 °/s。静止时可模拟单轴约 9.81 m/s² 的加速度。以上数值仅用于测试。

### 6.2 用 ffprobe 检查 MP4

在宿主机上将待测文件命名为 `sample.mp4`，运行以下命令。

```bash
# 查看全部轨道，检查 H.264、AAC、gpmd 和 GoPro MET
ffprobe -v error -show_streams \
  -show_entries stream=index,codec_type,codec_name,codec_tag_string,time_base:stream_tags=handler_name \
  -of json sample.mp4

# 查看第一条数据轨的包时间和大小
ffprobe -v error -select_streams d:0 -show_packets \
  -show_entries packet=pts_time,dts_time,duration_time,size \
  -of csv=p=1 sample.mp4

# 检查首个数据包的十六进制内容，开头应为 44 45 56 43（DEVC）
ffprobe -v error -select_streams d:0 -read_intervals '%+#1' \
  -show_packets -show_data -show_entries packet=data sample.mp4
```

检查数据轨的 `codec_tag_string=gpmd`、`handler_name=GoPro MET`、递增的 DTS 和尾包时长。再使用 [GoPro GPMF 解析器](https://github.com/gopro/gpmf-parser) 检查嵌套结构、两路样本数及缩放后的物理量。仅看到数据轨还不能证明 Gyroflow 能识别样本。

### 6.3 用 Gyroflow 和板端录像验收

- [ ] 将 MP4 单独放入空目录，直接打开视频，无需手动选择运动数据文件即可看到陀螺仪、加速度计曲线。
- [ ] 对照模拟输入检查采样率、三轴正负方向、数值和持续时间。短录像和尾包无样本丢失，第二次录像不会混入第一次的数据。
- [ ] 板端实录静止、分别绕三轴旋转、快速往返的片段，核对运动方向和画面。对比长录像首尾的同步偏差，记录是否存在漂移。
- [ ] IMU 未启动或中途断流时，音视频仍能正常录制并播放。连续启停、录制中退出服务、板端相册回放均正常。
- [ ] 记录测试使用的固件、Gyroflow 版本、视频参数、IMU 采样率与量程，保留一段可复现的样片和检查结果。

若导入后没有运动数据，依次检查 `GoPro MET`、`DEVC`、容器长度及每个 `STRM` 最后的键。若曲线幅度异常，先查 `SCAL` 与 `SIUN`。若方向颠倒，检查安装方向和重复轴变换。若随时间逐渐失步，优先核对采集时钟、丢样统计及 `STMP` 与视频时间轴的关系。
