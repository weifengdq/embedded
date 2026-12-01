# stm32h723_yt8010a

STM32H723ZG + 裕太微 YT8010A (100BASE-T1) 最小工程, 裸机 lwIP + letter-shell。

- 完整说明 / 实测结果 / 命令列表: 见仓库根目录 `README.md`
- YT8010A 驱动: `LWIP/Target/yt8010a.c` / `yt8010a.h`
- shell 命令: `Shell/shell_port.c`

构建 (CMake + arm-none-eabi-gcc):

    cmake -S . -B build/Debug -G Ninja -DCMAKE_BUILD_TYPE=Debug \
          -DCMAKE_TOOLCHAIN_FILE=cmake/gcc-arm-none-eabi.cmake
    cmake --build build/Debug
    openocd -f interface/stlink.cfg -f target/stm32h7x.cfg \
            -c "program build/Debug/stm32h723_yt8010a.elf verify reset exit"

串口: LPUART1 921600 8N1 (STLINK-V3 VCP, /dev/ttyACM0), 网络: 192.168.0.68/24,
UDP echo 7, TCP iperf2 5001。
