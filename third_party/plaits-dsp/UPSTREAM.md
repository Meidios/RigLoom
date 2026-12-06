# Plaits DSP 来源

RigLoom 的 Macro Oscillator 使用原版 Plaits 1.2 的合成 DSP、查找表与三个六算子 FM 预置库。DSP 源文件保留原作者的授权声明。

- `eurorack` 固定在 `f4cfa7697095a28d292bff758beb51deb49b5a86`。仅引入 `plaits/dsp`、资源表和原版桌面测试用的 `UserData` 接口。 [原版源码](https://github.com/pichenettes/eurorack/tree/f4cfa7697095a28d292bff758beb51deb49b5a86/plaits)
- `stmlib` 固定在 `e3bd7c9cc00e4364166f9905c0509b6ffd0535ec`。引入 DSP 执行所需的文件。 [原版依赖](https://github.com/pichenettes/stmlib/tree/e3bd7c9cc00e4364166f9905c0509b6ffd0535ec)
- 桌面端使用原版 `TEST` 编译路径。MIDI 的音高和触发同时到达，所以桌面端将触发直接送入引擎。随机数状态通过线程局部变量交接，每个节点保留自己的随机序列。
- 为 MSVC 略过 GCC 的内联声明和重复静态成员声明，并为未使用的空资源表加上空指针占位。原有合成算法和工厂资源保持原值。
- RigLoom 以硬件时钟对应的采样率和原版 12 帧分块运行引擎，并用 JUCE 插值器适配宿主采样率。
