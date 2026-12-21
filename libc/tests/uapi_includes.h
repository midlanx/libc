// Los overlays de la libc, los headers de LLVM libc y los del kernel que ahora incluyen, juntos y en los dos
// órdenes (los consumidores son Mesa, libc++ y Swift: cada uno incluye en el suyo). Compila sin avisos en C23 y en
// C++23 (warning_level=3, werror). Si LLVM libc o el kernel hacen chocar uno, este TU no compila.
#pragma once

#include <dirent.h>
#include <elf.h>
#include <endian.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/mount.h>
#include <sys/resource.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/timerfd.h>
#include <time.h>
#include <unistd.h>

#include <asm/param.h>
#include <asm/socket.h>
#include <linux/fadvise.h>
#include <linux/fcntl.h>
#include <linux/limits.h>
#include <linux/mount.h>
#include <linux/signalfd.h>
#include <linux/sysinfo.h>
#include <linux/time_types.h>
#include <linux/timerfd.h>
