# Cross-compile for Linux RISC-V 64 (GCC, RVV 1.0) and run unit tests under qemu-user.
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR riscv64)
set(CMAKE_C_COMPILER riscv64-linux-gnu-gcc)
set(CMAKE_ASM_COMPILER riscv64-linux-gnu-gcc)
set(CMAKE_CROSSCOMPILING_EMULATOR qemu-riscv64-static;-cpu;rv64,v=true,vlen=256,vext_spec=v1.0;-L;/usr/riscv64-linux-gnu)
