# RigLoom

RigLoom 是用于 Windows x64 的音频与 MIDI 节点图 VST3。可以在 DAW 中搭建效果链、演奏乐器、试听分支混音，并为同一实例制作应用面板。

## 开始使用

Windows x64 用户可从 [GitHub Releases](https://github.com/Meidios/RigLoom/releases/latest) 下载安装包，运行向导并选择 DAW 使用的 VST3 目录。

安装器会把工厂预设复制到安装发起用户的「文档」目录下的 `RigLoom\Presets\Factory`。在默认预设库中打开 **Presets** 即可浏览，也可以用 **Open File** 从 Factory 目录打开单个预设。已有同名文件会保留，卸载后仍可使用保存在个人目录中的预设。

1. 将完整的 `dist/RigLoom.vst3` 文件夹放入宿主使用的 VST3 目录。在音频轨插入 **RigLoom**，或在乐器轨插入 **RigLoom Instrument**。编辑界面需要 .NET 8 Desktop Runtime x64 和 Microsoft Edge WebView2 Runtime。请保留 VST3 文件夹中的 `Contents/Resources/Editor`。点击 **Edit** 即可在插件窗口内搭建效果链。
2. 首次建库时，点击插件库右上角的刷新按钮进行增量扫描。以后启动时直接读取上次完成扫描的索引。展开分类或搜索名称，双击插件或拖入 Routing 画布即可添加。包含多个效果器的模块会弹出类别选择。
3. 在「Routing」中拖动节点标题调整位置。从右侧输出端拖到左侧输入端即可连线，也可依次点击两个端口。同一输出可分支，同一输入可接收多路。点击连线后可断开。选中效果器后可编辑参数、打开厂商界面或点击 **Bypass**。按钮为蓝色时效果器正常处理音频，红色时音频跳过该效果器。
4. 在 DAW 里播放轨道，实时监听 RigLoom 的音频或 MIDI 链。关闭插件窗口后，同一实例继续处理音频。再次打开会恢复上次的窗口大小和模式。
5. 应用模式和 Edit Mode 都可以从 **Presets** 旁的软盘菜单保存。选择 **Save**（Ctrl+S）更新当前快照，或选择 **Save As…**（Ctrl+Shift+S）指定文件。首次保存会打开预设信息表。另存成功后，后续保存会写入新文件。两种保存方式都会检查连线。
6. 点击 **Back** 返回应用面板。编辑会立即作用于当前轨道，正常保存 DAW 工程即可保留效果链。需要复用时，可单独保存 `.vspst`。
7. 在应用模式或 Edit Mode，点击顶栏右侧的 **Presets** 打开预设库。选择列表中的快照，也可以用窗口内的 **Open File** 加载其他目录中的 `.vspst`。DAW 使用当前轨道的输入，保存工程时会一并保存当前效果链。

### 演奏乐器与连接 MIDI

在 **RigLoom Instrument** 中添加乐器时，会自动创建或复用 **MIDI** 组件，将它的 **MIDI Out** 接到乐器。这个输出直接转发宿主所有通道的 MIDI，保留复音和事件时间。效果器版 RigLoom 仍从 **IN** 接线。打开已有预设时保留原接线。蓝色 MIDI 端口支持点击、拖线、分支、汇合与断开。

也可以在 **Built-in Modules → Triggers** 手动添加 **MIDI**。**Gate** 可接包络或 LFO 的 **Gate / Reset**。**Pitch** 和 **Velocity** 取最后按下的音，松键时回到仍按住的上一音，全部松开后 Gate 关闭，音高和力度保持到下一音。**Modwheel** 对应 CC 1。输入其他控制器编号（0–127），点击 **Add CC** 即可增加输出。将菱形端子拖到目标参数，再在 **Mappings** 中调节 Depth。**Pitchwheel** 以中心为零，输出范围为 −1 到 1，其余菱形端子将 0–127 映射到 0–1。

在 DAW 中为轨道选择 MIDI 输入，使用键盘演奏或播放 MIDI 片段。

要直接演奏内置模拟风格振荡器，在 **Built-in Modules → Oscillators** 添加 **OSC**。节点会接好 MIDI IN 和音频 OUT。默认 Tri-Saw 用 4 ct 的 Detune 带出慢拍频，混入 22% 的低八度 Triangle，Warmth 为 65%。要做扫频 Bass，可把 OSC 的音频输出改接 Filter，选择 Ladder、LP、24 dB/oct，再接到 OUT。[默认音色的 Bass 与 Lead 试听](docs/osc-demo.wav) · [Minimoog Model D 官方手册，第 17–18 页](https://api.moogmusic.com/sites/default/files/2022-11/Minimoog_Model_D_Manual.pdf#page=17)

六个内置振荡器共用 **Octave** 和 **Fine** 调音。Octave 按整八度调整，Fine 支持 ±600 音分和 Shift 0.1 音分步进，两项均可独立映射。旧快照中的半音、音分及映射会保留原有音高。

要演奏 Plaits 1.2 的原厂合成模型，在 **Built-in Modules → Oscillators** 添加 **Macro Oscillator**，也可以搜索 `Plaits`。节点自动接入 MIDI IN 和主音频 OUT。通过 **Model** 选择 24 个合成模型。三个 **6-Op FM** 模型各有 32 个工厂预置，用 **Harmonics** 选择。**Timbre** 与 **Morph** 的作用随模型变化。 [Plaits 1.2 官方文档](https://pichenettes.github.io/mutable-instruments-documentation/modules/plaits/firmware/)

**MIDI Gate** 使用 MIDI Velocity 与持续 Gate。**Strike** 由 Note On 或 Trigger 激发，适合鼓、物理建模和 LPG 瞬态。**Drone** 持续播放，连接 Trigger 后可继续激发模型。用 **Octave** 和 **Fine** 调整主音高。单独用 Trigger 演奏时，起始音高由 **Root** 设定。**OUT** 和 **AUX** 各自输出单声道信号，可独立接入效果、Analyzer 或 OUT。**Model** 支持调制，接入触发时会在下一次 Strike 采样模型选择。**Node Parameters** 提供 Level、Decay、LPG Color 与内部包络的调制量。 [DSP 来源和许可](third_party/plaits-dsp/UPSTREAM.md)

在 **Built-in Modules → Oscillators** 添加 **Operator**，即可通过 MIDI 演奏 DX7 六算子 FM，支持 16 声部、32 种算法、Velocity、Sustain 和 ±2 st Pitch Bend。节点会接好 MIDI IN 和 **AUDIO**。也可以把 **Trigger** 接到节点，以 **Root** 和 **Trigger Velocity** 演奏。**Operators** 显示算子路由，点击算子可静音或恢复。**Envelope** 显示 Carrier 包络和播放期间的 **ENV** 轨迹。 [Operator 原版说明](https://signalfunctionset.com/projects/operator/)

**Bank** 和 **Voice** 浏览内置的 96 个 Plaits FM 音色。Bank 旁的文件按钮可导入 DX7 `.syx`，包括 32 音色 Cartridge 和单音色文件。**Node Parameters** 可移除当前导入的库。**Octave**、**Fine**、**Brightness**、**Feedback**、Bank 和 Voice 均可通过画布连线调制。**AUDIO** 带 DX7 幅度包络，**VCO** 保持载波的峰值幅度，释键后保留最后音高供外接 VCA 塑形。**ENV** 是从 AUDIO 跟踪得到的单极调制信号。导入的音色随快照和 DAW 状态保存。 [DSP 来源和许可](third_party/msfa-dx7/UPSTREAM.md)

要做 PWM（脉宽调制），将 OSC 的 **Waveform** 切到 **Pulse**。**Pulse Width** 控制每个周期中高电平所占的比例，50% 是方波，默认 42% 对应原版 Pulse。可以先把 Pulse Width 设为 50%，将 0.5 Hz 的双极 LFO 输出拖到 OSC 的调制输入，选 **Pulse Width**，再把右栏 **Mappings** 中的 **Depth** 设为 20%。持续按一个音即可听到谐波来回变化，节点波形会跟着移动。

同一个 VST3 包提供效果器和乐器两种轨道入口。两者均接收宿主 MIDI，乐器入口输出立体声，效果器入口还可处理轨道输入。

### 用 Arpeggiator 演奏琶音

从 **Built-in Modules → MIDI Effects** 把 **Arpeggiator** 拖到 MIDI 组件与乐器之间的蓝线上。蓝线高亮后松开，原来的音频输出保持不变。也可以在空白处添加，手动连接 **MIDI Out → Arpeggiator → 乐器**，或将处理后的 MIDI 接到 **OUT**。旁通时原样演奏输入的音符。

- 用 **Style** 或左右按钮切换 18 种音序。图中实心音符标记当前步。**Play Order** 按弹奏顺序排列，**Chord Trigger** 一起触发整个和弦。**Random Other** 先用完本轮的音再重新排列，**Random Once** 保持同一组随机顺序，直至输入音符改变。
- 打开 **Hold** 后松开所有琴键会保留和弦，下一组按键会替换它。按住至少一个琴键时，可以继续加音，或再次按下已锁定的音将它移除。**Offset** 改变音序起点。
- **Sync** 开启时，**Rate** 使用宿主速度下的音符时值，关闭时使用毫秒或秒。**Gate** 控制单音长度，超过 100% 时相邻音可重叠。
- 在 **Groove** 中选择 **Swing 8**、**Swing 16** 或 **Swing 32**，分别按八分、十六分或三十二分音符分组。用 **Swing** 旋钮、百分比输入框或调制映射调节强度。0% 为直拍。默认值 60% 保留旧预设的律动，每组前后两段分别占 60% 和 40%。调到 100% 时，前后两段按三连音的 2 比 1 划分。选择 **Straight** 会隐藏旋钮和输入框，保留上次设定。
- **Steps** 是原音序之后的移调次数。**Chromatic** 下 **Distance** 使用半音，其他音阶按 **Root** 和 **Scale** 使用音级。**Repeats** 限制包含各次移调的完整音序重复次数，**Infinite** 持续循环。
- **Retrigger** 选择新按键或节拍触发，**Beat** 模式用 **Interval** 设定间隔。启用 **Velocity** 后，力度在 **Decay** 时间内从原始力度渐变到 **Target**，打开 **Retrig** 可让力度变化跟随音序重新开始。

音序排列参考 [Ableton 的音序图示](https://www.ableton.com/en/live-manual/11/live-midi-effect-reference/#arpeggiator)，演奏参数参考 [Live 12 的 Arpeggiator 说明](https://www.ableton.com/en/live-manual/12/live-midi-effect-reference/#arpeggiator)。RigLoom 使用自身的音阶库和独立的 Swing 强度参数。

### Signal Function Set 组件接线

- **Crystal** 的 **Emitter A / B** 和 **Cistern** 的 **Source L / R** 可接两路独立信号。每条独立输入取左右平均后送进对应声源。**Stereo** 保留左右声道，三种输入可以同时混入。
- **Band** 的 **Enable A–D** 由高电平开启对应频带，断线后回到该频带的 Enable 开关。**Mix** 和四个 Band 输出可以独立接入后续处理。
- **Wake** 的 **MIDI All** 将四个赛车的 Pitch 和 Gate 转成 MIDI 通道 1–4 的音符。**MIDI 1–4** 可分别接到不同的乐器或 OUT。原有 Gate、Crash、Pitch 和 Score 仍可接时钟、触发或调制。音符时值跟随 Gate Length，力度固定为 100。
- 这九个节点的同类输入或输出各共用一个端口，悬停可看端口类型。连线涉及多路时，菜单会先列出可选输出，再列出可选输入。每条线各自保存通道，例如 **Crystal · Quad C** → **Cistern · Source R**。
- Loom 的新音频连线从 **Mix** 输出建立。端口名称可在悬停提示和右侧接线详情中查看。旧快照已有的分弦输出连线按各自的弦继续播放。
- 选中组件可在右侧 **Inputs / Outputs** 查看具体连到哪一个端口，点击连接可断开该条线。调制参数和 Depth 仍在 **Mappings** 编辑。

### 内置颗粒、Shimmer 和频谱动态效果

- 在 **Built-in Modules → Granular** 添加 **Typhoon**。节点合并了 Typhoon 与 MesoTyphoon 的 11 种模式。**Mix** 为 0% 时输出延迟对齐的原始立体声，**Wet Gain** 只调整湿声，范围为 ±24 dB。Granular 的默认 Density 为 80%，便于接入音频时直接听到颗粒。**Beat Repeat** 从 **Trigger / Clock / Gate** 读取外部脉冲间隔，同一端子也可驱动 **Chaotic Pendulum** 和 **ADSR Envelope**。旧快照中的 Clouds、Typhoon 和 MesoTyphoon 仍可按原模式编号和接线载入。 [DSP 来源与许可](licenses/Texture-DSP-MIT.txt)
- 在 **Reverbs** 添加 **Ametista**。用 **Interval** 选择 Shimmer 音程。**Controls → Chimes** 编辑铃声的密度、声音和立体声散布。铃声可跟随输入音高，也可以直接接 MIDI 音符。**Crystallize** 锁住混响尾音。
- 在 **Dynamics** 添加 **Spectral Compressor**。**Down Ratio** 压低超过阈值的频率，**Up Ratio** 提升低于阈值的频率。需使用外部检测信号时，从音频输入端子菜单选择 **Sidechain**，再切换检测模式。**Window** 改变处理延迟，**Overlap** 调整时间分辨率和处理负载。

含这五个节点的快照使用 v49，保存节点参数、映射和接线。重新加载时从空 DSP 缓冲开始。Ametista 与 Spectral Compressor 按参考功能独立实现，使用 RigLoom 的控件和音频处理链。

### 经典动态与被动均衡

在 **Built-in Modules → Dynamics** 添加 **OTT、FET 76、Opto 2A、G Bus Compressor、EL8 Dynamics**。**Passive EQP-1A** 位于 **Equalizers**。组件库也可以用原机名称搜索。

| 节点 | 控制和实现依据 |
| --- | --- |
| OTT | 三段分频，各段有独立阈值和输出 Gain。**Depth** 设定动态处理量，**Time** 同时缩放各段的 Attack 和 Release，**Upward / Downward** 分别控制两个方向。参考 Vital 的多段处理结构，在 RigLoom 内重建。 [vitOTTx](https://github.com/Sakhnovkrg/vitOTTx) |
| FET 76 | Input 驱动固定阈值，提供四档标称 Ratio 和 **All Buttons**。Attack 以 µs 显示。接入 WetCompressor 的变压器、FET 增益单元和放大级，使用 RigLoom 的连续时间控制。 [WetCompressor 与 MIT 许可](licenses/WetCompressor-MIT.txt) · [1176 手册](https://help.uaudio.com/hc/en-us/articles/34530260482324-1176-Classic-FET-Compressor-Manual) |
| Opto 2A | **Peak Reduction** 设定光电压缩量，**Gain** 补偿输出。**Compress / Limit** 改变曲线。释放包含快速恢复和随持续电平变化的慢速恢复。 [LA-2A 手册](https://help.uaudio.com/hc/en-us/articles/19378009641748-LA-2A-Tube-Compressor-Manual) · [Axell 参考](https://github.com/zmardanian/axell-duo-compressor) |
| G Bus Compressor | 立体声联动、2:1 / 4:1 / 10:1、分档 Attack 和 Release，以及随节目变化的 **Auto**。**Sidechain HP** 只滤检测信号。 [SSL G Bus 参考](https://help.uaudio.com/hc/en-us/articles/30847649785748-SSL-4000-G-Bus-Compressor-Manual) · [ReNo Mellow](https://github.com/renothestraws/reno-mellow) |
| EL8 Dynamics | 1:1 至 Nuke 八档，10:1 使用光电式释放。**Dist 2 / Dist 3** 提供两种谐波响应。Detector 的高通、频段强调和 Audio 的高通分别切换。 [EL8 手册](https://s3.amazonaws.com/sonicc/uploads/Empirical-Labs-EL8-Distressor-Owner-Manual.pdf) · [ReNo Mellow](https://github.com/renothestraws/reno-mellow) |
| Passive EQP-1A | 低频 Boost 和 Atten 可叠加形成隆起和下挖。高频 Boost 可调 Bandwidth，另有独立高频衰减。面板显示响应曲线。频响使用 RigLoom 的被动 EQ 滤波器，另配可切换的 Tube Color。 [EQP-WDF-1A 参考](https://github.com/ABSounds/EQP-WDF-1A) |

FET 76、Opto 2A、G Bus 和 EL8 可通过同一个音频端子的菜单选择 **Stereo** 或 **Sidechain**。含任一新增经典节点的快照使用 v50，保存精确参数、映射和接线。

### 用 Limiter 控制采样峰值

在 **Built-in Modules → Dynamics** 添加 **Limiter**。用 **Input Gain** 驱动限幅，用 **Ceiling** 设置采样峰值上限。左右声道共用增益衰减。面板显示 **Gain Reduction** 和 **Output Peak**。**Lookahead** 提供 1.5、3 和 6 ms，默认 3 ms，切换时更新宿主和并行链的延迟补偿。默认使用手动 **Release**，也可用秒表图标开启随输入而变化的 **Auto Release**。含 Limiter 的快照使用 v51。 [kHs Limiter](https://kilohearts.com/products/limiter) · [Ableton Live Limiter](https://www.ableton.com/en/live-manual/12/live-audio-effect-reference/#limiter)

### 在 DAW 中录制面板自动化

在 RigLoom 载入快照后，在 DAW 的插件自动化列表中选择控件名称。打开宿主的自动化写入，播放时操作 RigLoom 面板即可录制。旋钮和推子支持连续包络，切换按钮记录开关，触发按钮记录按下和松开。回放包络时，即使关闭 RigLoom 窗口，控件映射的所有目标仍会响应。

### 在 DAW 里切换 Panel Snapshot

点击应用模式顶部的**相机按钮**展开或收起 Snapshot 列表。**New** 会记录当前 Fader、Knob、Toggle 和 Vector 两轴的位置。每行左侧的相机按钮用当前状态更新这一行，右侧的播放按钮还原已记录的状态。当前 Snapshot 的名称高亮，琥珀色圆点表示控件值已改动。右键行或点击列表顶部的菜单可复制、重命名和删除，也可使用 Ctrl+D、Ctrl+R 和 Delete。

**Transition** 设置下一次还原的过渡时长。在数值上向上拖动增加时间，向下拖动减少时间，单击可输入精确到 0.1 ms 的数值。范围为 0.0–10000.0 ms，默认 0.0 ms 表示立即切换。

还原时，连续控件按时间线性移动，实时驱动映射目标。Toggle 在终点切换，瞬时 Trigger 不参与记录。RigLoom 在过渡结束时向 DAW 报告最终参数值。途中再次切换 Snapshot 会从当时的位置开始，手动操作或 DAW 自动化可以单独接管一个控件。列表、当前条目和 Transition 随 DAW 工程和从 Edit Mode 保存的 .vspst 文件保留。控件按标识绑定，重命名或移动后仍可还原。

每个 RigLoom 实例预留 256 个面板自动化参数。每个 Vector 控件使用其中两个，分别对应 X 和 Y。首次加载时按快照中的控件顺序分配，超出的控件仍可在面板上手动操作。部分宿主会缓存参数名称，显示为 `Panel 1`、`Panel 2` 等；也可以用宿主的参数学习功能，操作一次目标控件来选中对应参数。重新加载同一快照的修改版时，保留的控件继续使用原参数编号。

### 在 Panel 添加切换和监看组件

从左栏 **Panel Components** 拖入控件，选中后在右栏设置来源。**Stereo Correlation Meter** 位于 **Meters**。

Panel 卡片默认隐藏名称。选中控件、分析器、Panel Component 或 Sharingan 后，可在右栏开启 **Show Name**。这个设置随快照和 DAW 工程保存。编辑时可拖动卡片顶部的手柄来移动。

- **Snapshot Bar** 可选最多八个 Panel Snapshot。点击按钮按当前 Transition 切换，当前 Snapshot 按钮高亮。Snapshot 改名后，面板按钮同步更新。
- **Mode Selector** 直接绑定 Filter 的 Mode、Delay 的 Mode、OSC 的 Waveform、内置开关或有 2–16 档的第三方离散参数。当前选项随参数更新，绑定后的组件占用一个 Panel 自动化参数。
- **Modulation Scope** 显示最近四拍的实时调制轨迹。可以在右栏选来源，也可以在 Routing 将 LFO、Envelope 或其他调制输出连到 Analyzer 上同名的调制输入。宿主暂停音频处理时，轨迹停在最后一帧。
- **Parameter Readout** 显示目标参数的实际值和单位。开启 **显示 Base Value** 后，同时查看基准值和调制后的读数。
- **Stereo Correlation Meter** 接到所选音频输出，显示最近 300 ms 的 L/R 相关度。完全同相读作 +1，完全反相读作 −1。静音或单侧有信号时读数显示为空。
- **Snapshot Morph** 将两个 Panel Snapshot 设为 A、B，用推子混合两者共有的 Fader、Knob 和 Vector。拖动时，手动操作或宿主自动化可以接管单个控件。

六个组件的布局与绑定随 DAW 工程和 `.vspst` 保存。包含这些组件的 Preset 使用 v33 格式。

### RigLoom 预设目录

首次打开 RigLoom 的界面时，会在 Windows 的「文档」中创建 `RigLoom\Presets`。在 Edit Mode 打开 **Settings → Presets** 可查看当前目录，点 **Open Folder** 可直接进入。把 Edit Mode 导出的 `.vspst` 放进去，RigLoom 会在后台发现子目录里的快照，并随文件变动更新列表。单击选择，双击或按 Enter 加载。点击 **Edit Chain** 可在 Edit Mode 打开所选 Preset。按 Esc 返回上一级。

预设库使用独立窗口，默认约 1000 × 680，会按屏幕可用空间调整。左栏可以组合类型、分类、最低评分和标签筛选。中间列表显示名称、类型、分类、作者和 **Rating**，搜索也会匹配标签和相对路径。窄窗口用顶栏的 **Filters** 和 **Edit Info** 切换侧栏。

选中预设后，在右栏编辑信息，或按 F2 聚焦名称。**Tags** 支持用逗号或换行分开多个标签。评分为一到五颗星，再点当前评分可清除。点击 **Save** 将信息写入 `.vspst`。旧预设没有评分和标签时显示为空，文件名和一级子目录仍可作为默认名称和分类。

在预设库中点击 **New** 会打开空白的 **Routing** 草稿。第一次点 **Save** 时填写名称、分类、作者、评分、标签和备注，确认后保存到预设目录。新建和编辑预设时，点击 **Category** 右侧的箭头选择库中已有分类，也可以直接输入新分类。选择 **Uncategorized** 可清空分类。取消填写可回到编辑界面。此后点击 **Save** 会更新同一份预设。

排序、列宽、窗口位置和尺寸、最大化状态、搜索词及筛选保存在本机。关闭插件界面或重启 DAW 后，列表会恢复选中项和滚动位置。选中项已移除时，列表会选中恢复后视野内的第一条预设。原位置完全不可见时，窗口会在宿主插件所在的屏幕打开。

在 **Settings → Presets** 点 **Change Folder** 可选择自己的预设目录，点 **Reset** 可切回「文档」下的默认目录。点击 **Save** 应用，已打开的预设浏览器会自动更新。同一宿主里的 RigLoom 实例共用目录设置，各轨加载的快照独立。移动或删除预设文件后，已保存的 DAW 工程仍可从工程内的状态恢复效果链。

点击 **Name**、**Type**、**Category**、**Author** 或 **Rating** 表头排序，再点同一列反转升降序。拖动表头右侧的分隔线调整该列宽度。列宽超出窗口时，可用列表底部的滚动条查看其余列。

插件工具栏的 **Edit** 打开当前实例的节点连接和应用面板编辑器。点击 **Back** 即可继续操作刚编辑的应用面板。

从 DAW 应用页切换 Preset 时，若当前效果链有未保存的修改，Presets 会询问是否保存、另存为、放弃修改或取消。选择保存或另存为时，写入成功后再加载目标。目标加载失败时仍保留当前效果链。另存为会把当前效果链保存为独立 Preset，原文件也会保留。

如果另一个窗口已经更新了同一 Preset 的效果链，旧窗口会保留草稿并提示另存为。仅修改名称、分类、作者或类型后仍可保存效果链，最新的 Preset 信息会一并保留。旧 DAW 工程如果缺少原文件的版本记录，可先另存为，建立新的保存记录。

两种模式共用旋钮、推子、切换按钮、触发按钮及调制波形的矢量图形。快照里的刻度、零点、自定义颜色、分区和分析表头会带到 DAW。RigLoom 的字体随 VST3 包一起分发，更新时请复制整个插件文件夹。已有的 `.vspst` 直接打开即可。

工具栏左侧的电源图标控制整条效果链的 **Bypass**。蓝色表示正常处理，红色表示立体声干声直通。按钮与宿主的 VST3 Bypass 参数联动，开关状态随 DAW 工程保存。

从旧版升级时可继续使用原有的插件库、收藏、自定义分组及 `.vspst`。新包保留了旧效果器和乐器的 VST3 类 ID。宿主插件目录应只保留一个版本，以免相同类 ID 冲突。

`dist/Examples/Parallel Space.vspst` 演示 kHs Delay 与 kHs Dual Delay 并联汇入 kHs Reverb，再接 OUT。应用面板包括双极性 Delay balance 推子、Reverb mix 旋钮与 Reverb bypass 按钮。目标机器需要安装对应的 Kilohearts VST3，在 DAW 中播放音频轨即可监听。

`dist/Examples/Gain -15 dB.vspst` 是编辑模式导出的实测快照，使用 Kilohearts 的 kHs Gain VST3，附带两秒测试音。效果器增益为 −15 dB。

### Image Scanner 试听快照

在 **Presets → Open File** 打开 **dist/Examples** 中的 **Image Scanner 01–08**。播放宿主即可听到声音。这组快照使用内置组件，并各自内嵌同一张 **Chromatic Bands.png**。

- **01–07** 分别是 Color Only、Brightness Only、Add、Multiply、Divide、Subtract 和 Difference。七份快照的 X Rate、Y Rate、Pixel Step 和 Output 分别为 110 Hz、0.2 Hz、8 px 和 −10 dB，扫描起点也一致。Y 轴每 5 秒循环一次。
- **08 Filter Cutoff** 由 Drone 模式的 Macro Oscillator 提供持续音。Image Scanner 以 0.5 Hz 水平扫描明暗，Y 轴固定，菱形 **Modulation** 输出以 44% Depth 调制低通 **Cutoff**。

## 嵌套 RigLoom

1. 在插件库中搜索 **RigLoom**，把它拖到音频线上。使用完整发布包时，进入编辑模式后便会在「多效果 / Multi-Effects」中提供 RigLoom。
2. 在嵌入的 RigLoom 面板中点击 **Presets**，从预设库选择内层 `.vspst`。使用简化面板时，双击 RigLoom 节点打开独立窗口。可以直接操作内层应用面板，也可以在外层继续串联、并联其他节点。
3. 在编辑模式中导出外层快照。每个 RigLoom 节点分别保存自己的内层状态，移动原来的内层文件后仍可还原。编辑并重新导出内层文件后，可在对应节点重新载入该文件以采用新版本。

在 DAW 中用支持嵌套的 RigLoom 打开外层快照即可播放整条链。内层使用的第三方效果器也需要安装在播放电脑上。

## 设置、反馈与更新

RigLoom 默认使用 **Neumorphism**，以石墨灰和微浮雕表现控件层次。在 **Settings → General → Theme** 可切换到 **Graphic Realism**，使用扁平黑灰底、银灰标题条和亮绿的数据高亮。点击 **Save** 后，所有实例的应用面板和编辑界面共用这个选择。原 Dark 和 Graphite 的选择分别保留为 Neumorphism 和 Graphic Realism。旧 Light 或 Follow System 设置会回退到 Neumorphism。两套主题的界面规范见 [主题设计与验收](AGENTS.md#主题设计与验收)。

在 Edit Mode 打开 **Settings**。**User Guide** 可离线查阅操作步骤，**Feedback** 可打开 GitHub Issues 和本机日志目录，**About** 显示当前版本和项目主页。

在 **Updates** 可手动检查 GitHub 稳定版并查看发布说明。勾选自动检查并保存后，每天首次进入编辑器时检查一次。有新版时，下载 Windows x64 安装包，等待 SHA-256 校验成功，保存工程并关闭使用 RigLoom 的宿主，再从安装包目录运行向导，选择原来的 VST3 目录。

修改根目录的 `VERSION`，提交全部发布输入后，运行 `.\build.ps1 -Installer`。依赖、验收清单和发布步骤见[发布基线](docs/发布基线.md)。只发布与验收记录匹配的文件，标签指向记录中的提交。

## 插件库与扫描

RigLoom 界面使用英文。旧插件索引里的内置分类会在打开编辑器时以英文显示，无需重扫。厂家、自定义分组和插件的原始声明保留原名。

插件扫描由用户手动启动。左侧插件库的刷新按钮执行增量扫描。**Settings → Plugin Folders**也提供以下两个按钮。

- **Incremental Scan**检查已配置目录中的新增、变更和移除项。指纹相同的模块复用上次结果，包括已有的失败记录。从旧版升级后，第一次手动刷新可利用既有元数据缓存建立完整索引。
- **Full Scan**重新读取全部已配置目录中的模块，包括缓存命中和之前读取失败的模块。扫描完成后替换插件库索引。

保存设置只更新配置。在 **Plugin Folders** 编辑目录后直接点击扫描，会先保存当前目录，再按所选模式开始扫描。进度在设置页和插件库中都可查看。

扫描时，RigLoom 在独立后台进程中读取 VST3 插件工厂的音频类和子类别，以及 VST2 插件报告的类别。悬停在插件名称上可查看原始声明。只有通用声明的模块会参考随包元数据、本机已有的 REAPER 分类和名称，仍缺少细分类别的效果器归入 General Effects（通用效果器）。缺少可用信息的模块归入 Uncategorized（未分类）。

单击插件条目选中。按住 Ctrl 点击可增减选择，按住 Shift 点击可选中连续范围。多选后点 **Assign to Group**，选择已有分组或新建分组。也可以把选中的插件一起拖到自定义组名上。选择 **Automatic Category** 或删除自定义分组，插件会回到默认类别。文件夹加号可直接新建分组。

插件库的分组下拉框可在**By Type**和**By Vendor**之间切换。**By Vendor**会把同一厂家提供的 VST2、VST3 模块列在一起，也会列出已经放入自定义组的插件。可以搜索厂家或插件名称，并叠加收藏过滤。悬停在插件名称上可查看厂家，缺少厂家信息的模块归入**Unknown vendor**。重启后会恢复上次的分组方式。

点击插件名称左侧的星标可收藏或取消收藏。搜索框右侧的星标只显示收藏，可与名称搜索同时使用。收藏和自定义分组按本机模块路径保存，可跨快照使用。

## 节点与应用面板

Toggle Button 默认在按钮下方显示 Off 或 On，可在右侧取消勾选 **Show Value** 隐藏。Trigger Button 没有状态读数。两种按钮的映射端点仍可在右侧设置。

Panel 的 Fader、Knob 和 Button 在 **Parameter Mapping** 每行直接编辑 Min 和 Max，允许反向范围。在 **Edit Target** 中可分别设置 Start 和 End。连接或更换目标时保留目标当前值，操作控制器后才写入。支持 Bipolar 和旧快照。

Windows 默认启用 GPU 加速。DAW 应用面板使用 Direct2D，编辑模式使用 WebView2 合成。可在 **Settings → General** 切换 **GPU Acceleration**，保存后重新打开插件窗口生效。

![Parallel Space 节点图](docs/parallel-space.png)

- 点击画布顶部磁铁左侧的分栏图标即可开启「双视图」。按钮变蓝，左边显示 Routing，右边显示应用面板。左右拖动中线可以调整两侧宽度，用 Tab 聚焦中线后也可用左右方向键微调。两边可独立滚动。点击任一画布，左侧栏、右侧属性和磁铁按钮会跟随当前画布。磁铁高亮表示该画布已开启 8 px 网格吸附。再次点击分栏图标，当前画布会展开。本次编辑中重新打开双视图会沿用刚才的比例。
- 光标停在任一画布上，按住 Ctrl 向上滚动可放大，向下滚动可缩小，范围为 25% 到 400%。缩放以光标所在位置为中心，两张画布分别保留自己的视野。内嵌插件随画布缩放。插件限制最小尺寸时，RigLoom 会等比显示完整界面预览。导出时使用原始节点坐标和控件尺寸。
- 导出前，RigLoom 会检查总输出 OUT 是否接通音频输入或有 MIDI 来源的乐器。错误列表可定位断开的端口，接通后即可再次保存。
- 主通路已接通，但个别效果器的音频输入或输出留空时，会出现橙色警告。列表用画布上的实例编号区分同名插件。「返回检查连线」可定位第一个问题，「忽略警告并导出」会继续选择保存位置。直通与并联均可导出。效果器输出接给 Follower 或 Analyzer 监听也算已使用，可选的调制和 Gate 端口可以留空。
- 单个输入端会将所有上游立体声信号逐样本相加，两份相同的同相信号会增加约 6.02 dB。需要时在分支或总线上插入增益效果器。未接线的 OUT 输出静音，反馈环路会被拒绝。节点位置与信号处理顺序相互独立。
- 新建 Delay 和 Reverb 的 Mix Curve 默认使用 Equal Power，可在节点右侧的 Node Parameters 切换 Linear 和 Equal Power。
- 选中 OUT，在右栏开启 **Dry Compensation**，可补回末端 Delay 和 Reverb 因 Mix 降低的干声电平。串联或并联支路在 OUT 汇合时补回干声，沿途的 Audio Mixer 和 VCA 增益也作用于补偿信号。其它处理器的输出作为其后效果的干声参考。该选项默认关闭，随 Mix 调制和节点 Bypass 更新。
- 从插件库把效果器拖到一条音频线上，目标线加粗时松手，RigLoom 会把该支路接成「上游 → 新效果器 → 下游」。模块含多个效果器时，选定插件类后才改线。拖到空白处可以建立待接线节点。画布上已有的效果器也可拖到线上，移动原本串联的效果器会接回原位置的上下游。多路输入或输出节点会保留其分支。已有环路约束同样适用于插入。
- 画布顶部的「VST Window」开关可切换厂商原生界面和简化节点。可以直接调节展开的效果器，拖动标题移动整个节点。没有自带界面的效果器使用通用参数面板。RigLoom 会记住上次使用的显示模式。
- 选中插件后，右侧 **Inputs** 列出接入它的节点，**Outputs** 列出它送往的节点。每项标明信号类型，Split 输出会标明端口，Controller 和 Analyzer 会标明具体控件或分析组件。同一端口的多条映射显示条数；在下方 **Mappings** 可逐条编辑调制映射。
- 关闭「VST Window」时，双击插件节点可打开独立窗口，再次双击会带回对应窗口。开启「VST Window」后，可以直接操作尺寸匹配的内嵌界面。多个独立窗口可同时打开和分别关闭。
- 拖动节点的边或角可等比调整显示尺寸，25%–400% 的倍率随节点保存。缩放、平移或调整主窗口时，Routing 使用完整预览，画布停稳后恢复能匹配尺寸的内嵌界面。固定尺寸的插件点击预览可打开原尺寸独立窗口，无法截图时也会显示打开图标。启用 Bypass 后节点和内嵌界面会变灰，效果器把上游音频原样传到下游，乐器停止产生音频。
- 端口与连线按信号着色。琥珀色传音频，青绿色传连续调制，紫色传 Gate / Reset，玫红色传控件映射。实心点是输出，空心点是输入。监听支路另有虚线标记。可以从输入端或输出端开始拖线，匹配的端点会亮起，当前落点会出现高亮外圈。IN 可直接连接 OUT，也可与效果支路并联。
- 每张节点图自带 **Controller**。在应用面板添加旋钮、推子或按钮后，对应名称会出现在它的右侧。把输出点拖到插件本体，松手后在菜单里选参数，也可以先点输出，再点目标插件。搜索框支持参数名、方向键和回车，Esc 取消。重复拖线可控制不同插件的参数，每条线的范围及反向设置可在应用面板编辑。
- **Built-in Modules → Shaper** 中的七种组件都可以直接处理立体声音频。将黄色 Audio 端口接成 `IN → Shaper → OUT` 即可试听，也可将 Shaper 插在两个效果器之间。左右声道分别按同一组参数整形。
- 青绿色 Modulation 端口可同时处理 LFO、Envelope 或上一级的调制信号。每个 Shaper 接收一路调制输入，接入新来源会替换旧来源。Chebyshev 调整谐波阶数，−DC 可滤除直流。Distortion、Hard Clip、Quantizer 和 Wavefolder 分别提供软失真、硬削波、量化与折叠。AA 开关控制抗混叠处理。
- **Transfer、Curve、Curves、Segments** 支持直接编辑曲线。双击图中空白处或线段可添加 Point，双击内部 Point 可删除。拖动 Point 调整位置，按住 Alt 用左键上下拖动线段调节该段 Curve，在 Point 上同样操作可同时调节两侧的 Curve。首尾端点保留。**Curve** 的两个端点可水平拖动，设置映射范围。
- 在组件面板可精确输入所选 Point 的坐标和 Curve。**Transfer** 的 Draw Tool、Snap 和 Curve Preset 也在这里。曲线、参数和连线随工程或 .vspst 保存。
- 双击应用面板左栏的控件卡片，或拖入 Panel 画布即可添加。**Layout** 中的 **Label** 是透明的单行标题，**Comment** 是支持换行的说明卡片。添加后可以直接输入，双击已有文字可再次编辑。右侧可修改内容、颜色和尺寸。DAW 应用模式显示写好的文字，DAW 工程和 .vspst 均保存这些设置。
- 在应用面板左栏的「Analyzers」中添加分析组件，**Analyzer** 左侧就会出现同名输入。从 IN 或任意效果器的音频输出拖线接入，表头读取该位置的立体声信号。每个表头监听一个来源，接入新来源会替换原来源。同一输出可以接多个表头，也可同时送往下游效果器。
- 在应用面板的 Controls → Vector 中添加二维控制器。Vector-XY 独立输出 X 和 Y。Vector-4 混合四角，Vector-8 额外加入四条边的中点。在 Routing 中，从 Controller 的方向或轴输出拖到目标插件即可映射参数。拖动定位点同时调节两轴，双击原生面板的数值框可输入一位小数，双击或 Ctrl+左键点击网格可回到中心。
- **Oscilloscope** 显示 20 ms 的立体声波形，左声道使用组件颜色，右声道使用主题蓝色。**Spectrum** 用 4096 点 Hann FFT 显示两声道中较强的频率分量，从 20 Hz 到 20 kHz（最高到 Nyquist），纵轴为 dBFS。两者可在应用面板与编辑画布查看，Audio Source、名称、颜色和位置随 .vspst 保存。
- 在 **Panel → Meters** 中，每行左侧是横向表头，右侧是纵向表头。纵向电平条从下往上增长，读数在上，通道名在下。**Stereo Peak Meter** 分别显示 L/R Sample Peak，**Mono Peak Meter** 显示左右声道按 `(L + R) / 2` 合并后的 Sample Peak，单位均为 dBFS。
- **Loudness Meter** 显示 Momentary（M，400 ms）、Short-Term（S，3 s）和采用门限计算的 Integrated（I），单位为 LUFS。选中表头后，在右侧 **Visible Readings** 中独立勾选要显示的读数。隐藏读数期间继续计量。每个表头的方向、显示选择、名称、来源、颜色和布局随工程和快照保存。响度计算使用 [libebur128](https://github.com/jiixyj/libebur128/tree/v1.2.6)。
- 「Routing」默认开启 8 px 网格吸附。拖动节点标题、从左栏拖入效果器或内置组件、粘贴节点时，落点会对齐网格。框选后拖动其中一个节点，会以被拖节点的左上角对齐，整组保留原有间距。点击磁铁关闭吸附即可逐像素摆放。节点画布和应用面板可分别开关吸附，打开旧快照会保留已保存的坐标。
- 在画布空白处按住左键拖出选框，再拖选中组内任一节点的标题即可整组移动。Routing 和应用面板都支持按住鼠标中键拖动来平移视野。应用面板可以从空白处或控件上开始拖动，双视图中两侧独立平移。
- 在 Routing 多选后，点击所选节点右上角的 **Bypass** 会一起旁通所选插件和内置组件。整组已旁通时再点一次即可一起启用。一次点击可一步撤销。
- 在 Routing、Panel 和 DAW 原生面板中，双击旋钮或推子，或按住 Ctrl 单击，即可恢复该控件的默认值。双击数值框仍可编辑数值。
- 在编辑模式中，点击 Back 右侧的箭头或按 Ctrl+Z 撤销，按 Ctrl+Shift+Z 重做。Routing 和 Panel 共用历史记录，一次连续拖动计为一步。新建或加载预设会开始新的历史记录。
- 在 RigLoom 中，空格交给 DAW 的播放／停止。使用 Enter 操作有焦点的按钮或连线。编辑文字、打开下拉列表或操作模态对话框时，空格由当前界面处理。
- 右键效果器选「复制」，再右键目标位置选「粘贴」，或在画布内使用 Ctrl+C、Ctrl+V。当前实例可跨快照粘贴。副本保留复制时的插件状态、Bypass 状态、相对位置和组内连线。应用面板的映射仍指向原节点。
- 在任一画布按 Ctrl+D，或右键选「创建副本」，会在所选对象旁边生成一组副本，自动选中新副本。可以连续按 Ctrl+D，之前用 Ctrl+C 复制的内容依然可粘贴。Routing 中右键选「全选」或按 Ctrl+A 可选中全部节点。IN、OUT、Controller 和 Analyzer 可随组选中和移动。
- 在 Routing 中右键插件或内置组件的节点标题选 **Delete**，会移除该节点及其连线和参数映射。也可单选该节点后按 Delete。按住 Alt 并用鼠标左键单击一条连线，可直接断开该线。也可右键连线选「Disconnect」，或单击选中后按 Delete。
- 「应用面板」左侧是控件库。双击预览会在空位添加控件，也可以直接拖到画布上的指定位置。默认按 8 px 网格吸附，点击磁铁关闭吸附可逐像素摆放。
- 在面板空白处拖动可框选控件。按住 Ctrl 或 Shift 点击可逐个加入或移出选择，按住再框选可追加。拖动任一选中项的标题或按方向键可整组移动。可以从区域内部框选旋钮和推子，需要把区域一起移走时，将区域标题一并选中。
- 应用面板的右键菜单支持**Copy**、**Paste**、**Duplicate**、**Delete** 和 **Select All**，分别对应 Ctrl+C、Ctrl+V、Ctrl+D、Delete 和 Ctrl+A。按 Esc 可取消选择。复制控件会保留名称、颜色、值域、参数映射和按钮的 Gate 连接。跨快照粘贴时保留目标节点仍存在的连接。编辑名称或数值时可照常使用文本快捷键。
- 在控件库的**Layout**中添加**Region**，点击区域标题，在右侧输入「失真区」「混响区」等名称。可以把已有控件拖到区域内，也可以先选中区域，再双击控件预览放入其中的空位。区域始终位于控件下方，单独移动、缩放或删除区域时，控件保留各自的位置和参数映射。保存为 `.vspst` 后，RigLoom 会按相同的名称、位置和尺寸显示分区。
- 拖标题移动控件，拖选中控件的边缘或角点调整尺寸。横向推子的宽度和纵向推子的高度决定推子行程。在**Position & Size**输入有效的 X、Y、宽度或高度，画布会随输入更新，并遵循当前的网格吸附设置。标题获得键盘焦点后，方向键移动控件，Shift 加方向键调整尺寸。控件允许重叠，可用**Bring Forward** 或 **Send Backward**调整遮挡顺序。
- 推子和旋钮默认使用 **Unipolar**（0% 到 100%）。在右栏的 **Polarity** 可切到 **Bipolar**（−100% 到 +100%）。切换会换算当前值和自定义范围，保留控件在行程中的位置及映射参数值。多路推子和旋钮按 **Channel** 单独设置。旋钮和纵向推子向上拖动增大，横向推子向右拖动增大。也可在右栏精确输入范围和当前值。
- 选中控件、区域或表头，在右栏点色块、使用取色器或输入完整的 `#RRGGBB` 色值即可换色。点第一个色块可恢复主题配色。名称、控件值域和当前值也在输入有效值时立即生效。导出 `.vspst` 后，RigLoom 会还原这些设置。
- 当 LFO 或包络调制旋钮、推子映射的参数时，旋钮外圈或推子旁的灰线显示作用范围，沿线移动的彩点显示参数的实际位置。指针、推子帽和数值保留可编辑的基础值。例如绿色旋钮的基础值为 35%，双极 LFO 深度为 10% 时，绿点会在 25% 到 45% 的灰弧上移动。灰线使用当前主题的调制范围色。一个控件映射多个参数时，指示器跟踪列表中第一个已受调制、端点不同且效果器已启用的参数，反向映射也按控件刻度显示。
- 切换按钮每次点击后保持新的状态。触发按钮按下时发送开启值，松开时回到关闭值。两种按钮的端点都可以自定义，触发按钮的当前值随按压状态变化。
- 从 Controller 或调制输出拖线后，可直接点击目标组件的控件，或在内嵌及独立插件窗口中操作旋钮。参数菜单会定位并高亮对应项，点击该项或在菜单内按 Enter 才建立映射。部分插件需要轻拖才会报告参数，未报告的参数仍可搜索。
- 在「Parameter Mapping」选插件，再选目标参数，连线立即建立。起点和终点可在选参数前预设，也可随时调整。点「Add Target」可再绑定一个参数。每条映射都能单独编辑或移除，起点大于终点即可反向控制。例如可用一个推子同时将 Delay 的 Wet 从 10% 推到 90%，并将 Reverb 的 Mix 从 90% 拉到 10%。多个控件指向同一参数时，最后操作生效。
- 新控件默认跟随映射命名。第一个参数名用作控件名，额外目标的数量显示在其后，例如 `Wet +1`。移除首个映射后自动采用下一条，清空映射后恢复预设名。在「名称」里手动改名即可固定名称，勾选「Use Mapped Parameter Name」可重新开启。
- RigLoom 加载快照或还原 DAW 工程时，会按所有区域和控件的实际外框调整窗口。顶部工具栏只占一行，下方空间用于显示面板。即使面板搭在编辑模式画布右下方，打开时也能看到完整面板。在应用面板页拖动窗口的边或角，窗口会贴合 Panel 的宽高比，仅保留 4 px 外边距。顶部工具栏高度固定，控件和区域一起等比缩放。调制器页会按窗口宽度排成多列，放不下时可纵向滚动。旧快照仍按原控件顺序排版。DAW 工程保存控件值、映射和插件状态。

## 内置包络、LFO 与混音器

在「Routing」的插件库中展开「Built-in Modules」，双击波形卡或把它拖入画布。组件自带于 RigLoom，可直接使用。圆形端口传音频，方形端口传 Gate，菱形端口传调制值。将调制输出拖到插件面板或其调制输入，在弹出的菜单里搜索并选择参数，即可建立映射。调制器的 Node Parameters 和插件的 Plugin Connections 都提供 **Mappings**，按目标节点分组。点击行内参数名可更换 Target Parameter，同一行可调整 Depth（%）或删除这条映射。也可选中连线直接调整深度。一条输出可以同时控制多个参数，多路调制也可以叠加到同一参数。比如 Wet 基础值为 35%，双极 LFO 深度为 10%，得到 25% 至 45% 的湿度，断开所有调制后回到 35%。

编辑模式的内置组件可直接在节点上调节。拖动旋钮或点击下方数值精确输入，拖动标题移动组件。在 **Built-in Modules → Triggers** 添加 **Trigger**，把右侧方形输出连到 LFO 或包络左侧的 **Gate / Reset**。同一个 Trigger 可以驱动多个节点。接入的 LFO 跟随 Trigger 的 Rate，断开后恢复自身的 Rate。查看或编辑已有映射时，选中来源或目标节点，使用右侧栏的 **Mappings**。

| 组件 | 操作 |
| --- | --- |
| OSC | MIDI 单音振荡器，后按音优先，松手会回到仍按住的音。支持 Velocity、延音踏板与 ±2 st Pitch Bend。Waveform 可选 Tri-Saw、Saw、Pulse、Triangle。Pulse Width 在 5%–95% 内设置两个 Pulse 振荡器的脉宽，可映射 LFO 做 PWM。Octave 按整八度移调，Fine 在 ±600 ct 内调节两个振荡器和 Sub 的整体音高。按住 Shift 可用 0.1 ct 步进，也可直接输入数值。Detune 单独控制第二振荡器的音差，Sub 混入低八度 Triangle，Warmth 柔化高次谐波，Output 设置输出电平。七个旋钮都支持精确输入与调制。 |
| Sampler | 加载素材后通过 MIDI 演奏。选择 Gate、One-Shot 或 Loop，在波形上方拖动播放范围、下方拖动循环范围。Wrap 支持 Crossfade，Ping-Pong 支持往返播放；Key Track 和 Velocity 分别控制音高和力度响应。 |
| Tiny Sampler | 用 MIDI 或 Trigger 触发原音高 One-Shot。将 Audio Out 接到 Follower 的监听端可用采样驱动调制，接到 OUT 可并联叠加 Kick。用 Gain 和 Invert Polarity 调整叠加效果。 |
| Saturator | 在 Built-in Modules → Saturation 添加。Focus 从低频、宽频连续过渡到高频，Drive 设定驱动强度，图中显示各频段的小信号驱动增益。Mix 并联混合，Output 在混合后调节电平。Drive 0 dB、Output 0 dB 时保持干声。16 倍线性相位 FIR 过采样的延迟由节点报告，内部干湿和图中并联路径均已补偿。 |
| EQ | 在 Built-in Modules → Equalizers 添加。默认四段平直。双击图上空白处添加 Band，双击频点删除。拖点横向调整 Freq，纵向调整 Gain；Passive Low 的纵向调整 Boost，Atten 独立控制上方的宽带衰减。Bell 可调 Q，HP / LP 可切换 12 或 24 dB/oct。虚线显示选中 Band，实线显示总响应。删除 Band 时同步清理该段映射，其他 Band 保留原编号。 |
| Reverb | 在 Built-in Modules → Reverbs 添加。Pre-Delay 移动整条湿声，Bloom 调节晚期尾音建立的速度，Decay 控制尾部衰减。节点图分开显示早期反射与晚期包络，面板可直接调节 Pre-Delay、Decay、Bloom、Mix。右栏另有 Size、Damping、Mod Depth。用作发送效果时将 Mix 设为 100%。 |
| Delay | 在 Built-in Modules → Delays 添加。Clean 提供透明回声；Digital 在录入和反馈中应用 8 / 12 / 16 bit PCM 量化与可调 Bandwidth；Tape 可独立组合三个磁头，以最后启用的磁头反馈，Age 调整带宽、饱和与 Wow / Flutter。Free 的 Time 为 1 ms 至 3 s，Sync 跟随宿主或工程 BPM，提供四分音符及更短的时值（含三连音和附点，基础间隔上限 3 s）。点击时间图上的 H1、H2、H3 切换磁头，Mix 100% 可作发送效果，Feedback 上限为 90%。 |
| Filter | 立体声滤波器，提供 Ladder、MS-20、Ripples 三种风格。LP、BP、HP、AP、Notch 均可切换 12 / 24 dB/oct。Gain 位于输入级，范围 −24 至 +24 dB，正增益可逐步推入饱和。图中横向调整 Cutoff，纵向调整 Resonance；图形显示小信号幅频响应，AP 显示相位。三个旋钮都支持数值输入与调制映射。 |
| Phase Dispersion | 在 Built-in Modules → Filters 添加，把立体声音频接入节点。串联全通滤波器通过群延迟重塑瞬态，固定参数下保持平坦幅频响应。图上的横轴是频率，纵轴使用固定的对数群延迟刻度，Peak 显示当前最大群延迟。拖动竖线调整 Frequency，Amount 调整全通滤波级数，Pinch 把群延迟集中在 Frequency 附近。三项参数都支持精确输入和调制映射。 |
| Trigger | 节点右上方可切换 **Gate** 和 **Trigger** 输出。**Free** 跟随 DAW 时间线，跳转时相位随之定位。DAW 从停止切到播放时，**Retrig** 从头开始并循环，**Envelope** 运行一轮，连接的 LFO 停在终点。也可以在右栏选用 Panel 按钮手动重触发。 |
| ADSR、AD、AR | 接收来自 Trigger 或 Follower 的 Gate。AD 每次触发走完 Attack 和 Decay。AR 与 ADSR 在 Gate 关闭后进入 Release。 |
| Segments | 拖断点修改时间和幅度，双击曲线新增断点。也可用数值编辑断点及至下一点的弯曲度。可选单次、保持、循环、往返，并指定释放段。 |
| Follower | 默认监听主输入，也可把效果器音频输出接到监听端。调制端取两个声道中较高的峰值并平滑，Gate 端按开启门限、门限回差及关门保持时间开合。 |
| LFO、Curves、Wavetable LFO | 周期可用 Hz 或拍值，相位可自由运行、锁定时间线或在触发时复位。基础波形可选正弦、三角、锯齿、方波。Curves 可画一个周期，Wavetable LFO 的「Position」也能受应用面板或其他组件控制。 |
| Audio Mixer | 每条接入的立体声音频线生成一路输入推子。推子右侧的 S 可同时独奏多轨，M 静音优先，切换时保留推子值。顶部的 Output 横向推子调节混合后的总输出，可接效果器、其他 Audio Mixer、Follower、Analyzer 或 OUT。各推子均为 −60 至 +12 dB，默认 0.0 dB，最低位置静音。 |
| Modulation Mixer | 每条输入的 S 和 M 与 Audio Mixer 相同，只影响当前混音器，开关状态随快照保存。每路输入以 −100% 至 +100% 调节权重。信号相加后限幅至 −1 至 +1，再由 Output 横向推子调节总深度。默认 100.0%，0.0% 停止输出，负值反转极性。可送至插件参数、其他调制器的参数、VCA 的 Amplitude CV，或其他 Modulation Mixer。 |
| Invert | 反转一路调制信号的极性。例如输入 +0.6 时输出 −0.6，输入 −0.6 时输出 +0.6。Bypass 直通输入，断开输入后输出为 0。 |
| Random | 逐次产生随机调制值。未接线时可用 Hz、Beats 或 Bars 定时，Bars 的 Rate 表示每次换值间隔的小节数。接入 Trigger 或 Follower 的 Gate 后，每次触发换一个值。Smoothing 控制两次取值之间的过渡，Correlation 从反向变化过渡到独立取样，再到保持上一次的值。Amount 调整输出幅度，Polarity 切换单极与双极。 |
| VCA | Gain 旋钮设置增益，范围 −60 至 +24 dB，可由 Controller 映射。将包络或 LFO 接到 Amplitude CV 即可控制振幅，0 为静音，1 为设定增益。多路 CV 按各自的 Depth 相加后限制在 0–1。未接 CV 时直接使用 Gain。 |
| Scanner-4 / Scanner-8 | 在 Built-in Modules → Audio Utilities 添加。拖线到音频输入后选择 **Input 1–4** 或 **Input 1–8**。各路都有实时波形，推子从底部的 Input 1 扫到最上方的输入。拖线到调制端子后选择 **Scan CV** 或 **On/Off**。Scan CV 连接后，推子旁的实时点显示当前扫描位置，`+/−` 反转扫描方向，推子上的把手和 **Mappings** 均可编辑 Depth。相邻立体声输入以互补增益交叉淡化，空输入为静音，Bypass 淡回 Input 1。参考 [Vostok Trace 用户手册](https://www.vostokinstruments.com/trace-user-manual)。 |
| Image Scanner | 在 Built-in Modules → Modulation Utilities 添加，加载 PNG 或 JPEG。X Rate、Y Rate 独立扫描，0 Hz 定住该轴。选择 4–64 px 的 Pixel Step 和 Add、Multiply、Divide、Subtract 或 Difference。Color Mix 为 0% 时读明暗，100% 时读颜色。Audio 和 Modulation 可同时接线。点击图片设置扫描起点，也可用 Trigger 复位。图片随快照和 DAW 工程保存。 |
| Alt Warper | 在 Built-in Modules → Audio Utilities 添加。将立体声音频接入节点，选择 Mode，再用 Amount 调节。Amount 和 Window 可从 Controller 或调制输出拖线映射，Depth 在 **Mappings** 中调节。 |
| MS Split | Mid 输出左右相同的中置信号，Side 输出左右反相的侧向信号。各有独立横向推子，范围 −60 至 +12 dB。两路以 0.0 dB 接回同一 Mixer 即可还原立体声。 |
| LR Split | Left 仅保留左声道，Right 仅保留右声道。两个横向推子独立调节输出，范围 −60 至 +12 dB，默认 0.0 dB。 |
| Freq Band Split | 在节点上选择 2–16 段，拖动分频点或输入 Hz。默认三段，分频点为 250 Hz 和 2.5 kHz。采用 24 dB/oct Linkwitz–Riley 分频，各路相加后幅频响应平坦。输出按低到高编号，减少段数时保留仍存在的端口连线，移除超出数量的连线。 |
| Sample & Hold LFO | 每步抽取随机值并保持，支持固定 Seed 和 Smoothing。接入 Trigger 后按其节奏换值。 |

从调制输出拖到另一个调制器的参数输入，选择 Rate、Phase 或 Attack 等目标参数。同一来源可以调制多个参数，每条连线可在任一端的 **Mappings** 中独立调整 Depth、更换参数或删除。调制链支持多级串联，不能形成反馈环。

已接入调制的旋钮和推子会显示一个把手。上下拖动实时调整 Depth，按住 Shift 可细调，一次拖动记一步撤销。多路调制时点击把手选择来源。按住 Alt 左键点击可为当前 LFO 映射切换 Bipolar／Unipolar，同一 LFO 可以同时用两种极性调制不同目标。右栏 **Mappings** 可精确输入 Depth，也可将极性设回 **Follow Source**。

Alt Warper 用 2–32 ms 的 **Window** 定义外接音频的处理周期。对音高稳定的素材，可将 Window 调到基频的一个周期，让 **Odd/Even** 更准确地分离谐波。**Bend +/-**、**Asym +/-** 和 **Odd/Even** 在 50% 还原原始波形，其余模式在 0% 还原。**Quantize** 在周期内采样保持。**Remap 1–4** 共用一条可编辑的相位曲线，分别以单段、双段镜像、正弦分布和四段镜像应用。在图上双击增删曲线点，Alt 加左键调节曲率，精确值在组件面板中输入。节点向音频图和 DAW 报告固定的约 32 ms 延迟，Window、Mode 和节点 Bypass 切换时延迟保持一致。模式名称及振荡器行为参考 [Serum 用户手册](https://s3.amazonaws.com/decembercymatics/Serum_Manual.pdf#page=15)。

要用 **Phase Dispersion** 展开 Kick 的起音，将它串接在 Kick 后，在图上降低 **Frequency**，再适量提高 **Amount**。提高 **Pinch** 可以把延迟收窄到选定频率附近。图下方显示 Frequency 的最近音名。选中图表后可用方向键按半音移动，也可在读数框直接输入。**Amount** 为 0% 时直通，节点向 DAW 报告处理尾音。参数语义参考 [Disperser 官方手册](https://kilohearts.com/docs/disperser)。

要做随脚步变化的快照，把 Follower 的 Gate 分别接到 AD 和 Sample & Hold，再把 AD 映射到滤波器截止频率，把 Sample & Hold 映射到声像。要做对白混响避让，干声直通 OUT，湿声分支在混响后接增益插件，将干声 Follower 的连续输出以负深度映射到湿声增益。

Trigger 的 **Rate** 可以用 **Hz** 设置每秒周期数，或用 **BPM** 跟随宿主速度，选择音符时值（T 为三连音，D 为附点）。Retrig 和 Envelope 直接响应宿主的播放起点。默认的 **Gate** 输出在 Free 和 Retrig 每轮前半段保持高电平，Envelope 持续一整轮。切到 **Trigger** 后，每次触发输出一个采样点的脉冲。切换时保留已有接线，输出模式随快照保存。旧快照中的 Trigger 节点默认使用 Gate。旧快照的 Transport Start、Beat Pulse 和面板按钮继续按原设置运行，可在节点右栏的 **Legacy Trigger** 查看。关闭插件窗口后调制继续随音频处理。

## 兼容范围

- 子插件支持 Windows x64 VST2 DLL、VST3 文件及 VST3 目录包，处理模式为立体声有向无环图，支持串联和并联。
- 效果器须在目标机器上安装并可正常授权。模块文件名、格式、厂商与类别标识用于从扫描目录中重新定位；同名的 VST2 和 VST3 属于不同插件。厂商另行引用的 IR、采样库等资源仍由该插件管理。
- 快照最多容纳 64 个插件，效果链 XML 上限为 64 MiB。支持立体声效果器及具有立体声或单声道主输出的乐器。单声道乐器输出会复制到左右声道。当前音频图使用立体声主总线，外部侧链与多输出分轨尚未实现。
- 插件库先列出模块，添加时在独立进程中识别效果器类别。效果器正式实例化及 DSP 在宿主进程内运行。第三方插件自身崩溃可能影响 DAW。
- 载入前先构建候选链，全部成功后替换。缺少效果器、状态无效或格式版本不受支持时显示具体错误。

## 格式与工程

`.vspst` 使用 ZIP 容器。必需的 `chain.xml` 以 `VSPST` 为根，保存效果器实例和 `Patch` 描述。每个面板控件保存位置与宽高、叠放顺序、命名方式、范围、当前值和映射列表。每条映射分别记录节点 ID、宿主参数 ID、起点和终点。包含内置组件或自定义试听速度的快照写为 v3，额外保存组件、曲线、触发来源、调制深度、基础值和时钟设置。含乐器或 MIDI 连线的快照写为 v4，保存 MIDI 拓扑。使用混音器的快照写为 v5，并保存每路的电平或权重。使用 Gain 或分路组件时写为 v6，保存增益、分频点和每条连线的源端口。普通效果链仍写为 v2。使用 VCA 的 Amplitude CV 或新增内置参数调制映射时写为 v20。含 Sampler 或 Tiny Sampler 的快照从 v21 起内嵌音频素材。使用 Ping-Pong、Loop Crossfade、非默认 Key Track 或 Velocity、Invert Polarity 或对应的新参数映射时，保存为 v22。含 Filter 的快照写为 v24，保存输入 Gain 和 Slope。读取 v23 Filter 时按原有风格与模式还原 Slope，输入 Gain 为 0 dB。含 Delay 的快照写为 v25，保存模式、磁头、时值、染色参数及调制映射。重新载入时从空回声缓冲开始。含 Reverb 的快照写为 v26，保存七项参数与调制映射，重新加载时从空混响缓冲开始。含 EQ 的快照写为 v27，保存各 Band 的编号、类型、参数与映射。含 Saturator 的快照写为 v28，保留四项参数和映射。含 Scanner-4 的快照写为 v29，保存输入端口编号、推子位置、CV 极性及 Depth。含 Scanner-8 的快照写为 v54，可保存八路输入。含 Alt Warper 的快照写为 v30，保存 Mode、Amount、Window、Remap 点和映射。使用 Equal Power 或启用 Dry Compensation 的快照写为 v35。旧快照读取各节点保存的曲线，缺少 Mix Curve 时使用 Linear。含 Phase Dispersion 的快照写为 v36，保存 Frequency、Amount、Pinch 和映射。含 Macro Oscillator 的快照写为 v37，保存模型、参数、MIDI、OUT / AUX 连线和映射。含 Operator 的快照写为 v38，内嵌 DX7 音色库并保存音色选择、静音、参数、MIDI、AUDIO / VCO 连线和 ENV 映射。含 Image Scanner 的快照写为 v40，通过 Images 内嵌图像，保存扫描起点、参数和双路连线。使用 Crystal 的 Repeat Pitch 时写为 v41。使用独立声源输入、Band Enable Gate 或 Wake MIDI 连线时写为 v42，保存具体端口编号。显式设置映射极性时写为 v55。RigLoom 可读取 v1 到 v55，旧快照中的 Gain 会作为 VCA 载入。每个效果器节点保存模块标识与插件状态。旧快照中已有的试听附件会在保存时保留。实时处理使用 DAW 轨道输入。

- `desktop/` 包含 内嵌的 .NET 8 WPF / WebView2 编辑界面。两种模式共用 `desktop/ui/theme.json` 的 FrameNote 深浅主题颜色。
- `native/Chain.cpp` 负责效果器实例、快照与还原。`Routing.cpp` 负责拓扑排序、分支延迟对齐、汇合和面板映射。`Modulation.cpp` 实现两种模式共用的包络、LFO、门信号和参数调制。`Bridge.cpp` 将编辑命令、原生插件界面与宿主音频回调连接到同一条效果链。`Recall.cpp` 实现 DAW 插件。
- `build.ps1` 构建完整的 VST3 包，输出到 `dist/`。需要 Visual Studio 2022 C++ x64 工具链、Windows SDK、CMake 3.22+ 与能构建 .NET 8 WPF 的 .NET SDK。在项目目录运行 `.\build.ps1`。首次配置会拉取固定版本的 JUCE、FST 和 libebur128，可传入 `-JuceSource`、`-FstSource` 使用本地源码。
- 节点工作区和应用面板的交互参考 [Image-Line Patcher](https://www.image-line.com/fl-studio-learning/fl-studio-online-manual/html/plugins/Patcher.htm) 与 [Control Surface](https://www.image-line.com/fl-studio-learning/fl-studio-online-manual/html/plugins/Control%20Surface.htm)。
- 项目复用 [JUCE](https://github.com/juce-framework/JUCE/tree/8.0.8) 和 [FST](https://git.iem.at/zmoelnig/FST)，第三方许可文件位于 `licenses/` 和界面资源目录。回归测试位于 `tests/`。

