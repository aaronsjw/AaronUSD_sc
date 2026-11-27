# onnxruntime — ONNX Runtime C++ 运行时库

本目录存放 AI 推理用的 ONNX Runtime **官方预编译 C++ 库**（库文件被 `.gitignore` 忽略，仅本 README 入库；换机器需按下方说明重新下载）。

- 版本：**v1.32.0**
- 来源：https://github.com/microsoft/onnxruntime/releases/tag/v1.32.0

## 目录结构

```
onnxruntime/
├─ win-x64/          Windows x64
│  ├─ include/       onnxruntime_cxx_api.h、onnxruntime_c_api.h 等
│  └─ lib/           onnxruntime.dll（运行时）、onnxruntime.lib（导入库）
└─ linux-aarch64/    Linux ARM64（树莓派 5；Jetson 亦可运行 CPU EP）
   ├─ include/
   └─ lib/           libonnxruntime.so.1（运行时+链接）、providers_shared
```

## 用途

Qt 程序通过 `onnxruntime_cxx_api.h` 直接加载 `../ai_models/*.onnx` 做推理，**运行时不需要 Python**。
三个部署目标共用同一套 C++ 代码与 ONNX 模型：Windows x64 → 树莓派 aarch64 → Jetson（后期可换 NVIDIA JetPack 版 ORT 启用 CUDA/TensorRT EP）。

## 下载与整理

官方 GitHub 在国内可能很慢，可用 npmmirror 镜像：

| 文件 | 镜像地址前缀 |
|---|---|
| `onnxruntime-win-x64-1.32.0.zip` | `https://registry.npmmirror.com/-/binary/onnxruntime/v1.32.0/` |
| `onnxruntime-linux-aarch64-1.32.0.tgz` | 同上 |

解压后重命名：

- `onnxruntime-win-x64-1.32.0/` → `win-x64/`
- `onnxruntime-linux-aarch64-1.32.0/` → `linux-aarch64/`

可删除 `win-x64/lib/*.pdb` 减小体积（约 60MB）。

## 使用（qmake）

```qmake
win32 {
    INCLUDEPATH += $$PWD/onnxruntime/win-x64/include
    LIBS += -L$$PWD/onnxruntime/win-x64/lib -lonnxruntime
}
unix {
    INCLUDEPATH += $$PWD/onnxruntime/linux-aarch64/include
    LIBS += $$PWD/onnxruntime/linux-aarch64/lib/libonnxruntime.so.1
}
```

- **Windows 运行时**：把 `onnxruntime.dll` 复制到 exe 同目录（`.pro` 里会自动拷贝）。
- **Pi 运行时**：把 `linux-aarch64/lib` 加入 `rpath`（`QMAKE_RPATHDIR`）或 `LD_LIBRARY_PATH`。
- 升级 ORT 时，Windows 与 Linux 两套必须版本一致，并重新验证 `ai_models/*.onnx` 加载。
