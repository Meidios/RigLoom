# Operator 的 DX7 DSP

RigLoom 的 Operator 使用 [Google MSFA](https://github.com/google/music-synthesizer-for-android) 的 Apache 2.0 DX7 引擎。算子 DSP 取自 [Signal Function Set 的固定版本](https://github.com/stuart78/SignalFunctionSet-VCV-Rack/tree/cf861fc9836ac3e8e22c57114aaf386227edbd3f/src/msfa)，保留了该目录的 Apache 授权声明、Brightness、Feedback 和 VCO 行为。许可证随 [发行包](../../licenses/MSFA-DX7-Apache-2.0.txt) 附带。

RigLoom 将与采样率相关的查表、LFO 与包络状态放入各合成器实例，补充了 MSVC 兼容处理、DX7 键同步、包络阶段读数和算法拓扑读取。界面、连线和内置音色库使用 RigLoom 的组件与现有 Plaits FM 音色库。
