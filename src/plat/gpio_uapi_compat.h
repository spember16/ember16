/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [ember16-612] The gpio-cdev uAPI v2 (Linux 5.10+), for builds whose kernel headers are older: the softfp toolchain's
 * sysroot is Debian wheezy (Linux 3.2 headers, no <linux/gpio.h>). Only what src/plat uses, with the layout and ioctl
 * numbers of include/uapi/linux/gpio.h (GPL-2.0 WITH Linux-syscall-note); tools/plat612_test.sh checks the sizes and
 * ioctl numbers against a real 6.x header in the nk-build image. Newer headers: the real one is used. */
#ifndef SP16_GPIO_UAPI_COMPAT_H
#define SP16_GPIO_UAPI_COMPAT_H
#if defined(__has_include) && !defined(SP16_GPIO_COMPAT_FORCE)   /* the test forces ours */
#if __has_include(<linux/gpio.h>)
#include <linux/gpio.h>
#endif
#endif
#ifndef GPIO_V2_GET_LINE_IOCTL
#include <stdint.h>
#include <sys/ioctl.h>
#define GPIO_MAX_NAME_SIZE 32
#define GPIO_V2_LINES_MAX 64
#define GPIO_V2_LINE_NUM_ATTRS_MAX 10
#define SP16_U64A uint64_t __attribute__((aligned(8)))
#ifndef GPIO_GET_CHIPINFO_IOCTL
struct gpiochip_info { char name[GPIO_MAX_NAME_SIZE]; char label[GPIO_MAX_NAME_SIZE]; uint32_t lines; };
#define GPIO_GET_CHIPINFO_IOCTL _IOR(0xB4, 0x01, struct gpiochip_info)
#endif
enum gpio_v2_line_flag {
    GPIO_V2_LINE_FLAG_USED = 1UL << 0, GPIO_V2_LINE_FLAG_ACTIVE_LOW = 1UL << 1, GPIO_V2_LINE_FLAG_INPUT = 1UL << 2,
    GPIO_V2_LINE_FLAG_OUTPUT = 1UL << 3, GPIO_V2_LINE_FLAG_EDGE_RISING = 1UL << 4, GPIO_V2_LINE_FLAG_EDGE_FALLING = 1UL << 5,
    GPIO_V2_LINE_FLAG_OPEN_DRAIN = 1UL << 6, GPIO_V2_LINE_FLAG_OPEN_SOURCE = 1UL << 7, GPIO_V2_LINE_FLAG_BIAS_PULL_UP = 1UL << 8,
    GPIO_V2_LINE_FLAG_BIAS_PULL_DOWN = 1UL << 9, GPIO_V2_LINE_FLAG_BIAS_DISABLED = 1UL << 10
};
struct gpio_v2_line_values { SP16_U64A bits; SP16_U64A mask; };
enum gpio_v2_line_attr_id { GPIO_V2_LINE_ATTR_ID_FLAGS = 1, GPIO_V2_LINE_ATTR_ID_OUTPUT_VALUES = 2, GPIO_V2_LINE_ATTR_ID_DEBOUNCE = 3 };
struct gpio_v2_line_attribute { uint32_t id; uint32_t padding; union { SP16_U64A flags; SP16_U64A values; uint32_t debounce_period_us; }; };
struct gpio_v2_line_config_attribute { struct gpio_v2_line_attribute attr; SP16_U64A mask; };
struct gpio_v2_line_config {
    SP16_U64A flags; uint32_t num_attrs; uint32_t padding[5];
    struct gpio_v2_line_config_attribute attrs[GPIO_V2_LINE_NUM_ATTRS_MAX];
};
struct gpio_v2_line_request {
    uint32_t offsets[GPIO_V2_LINES_MAX]; char consumer[GPIO_MAX_NAME_SIZE]; struct gpio_v2_line_config config;
    uint32_t num_lines; uint32_t event_buffer_size; uint32_t padding[5]; int32_t fd;
};
struct gpio_v2_line_info {
    char name[GPIO_MAX_NAME_SIZE]; char consumer[GPIO_MAX_NAME_SIZE]; uint32_t offset; uint32_t num_attrs;
    SP16_U64A flags; struct gpio_v2_line_attribute attrs[GPIO_V2_LINE_NUM_ATTRS_MAX]; uint32_t padding[4];
};
#define GPIO_V2_GET_LINEINFO_IOCTL _IOWR(0xB4, 0x05, struct gpio_v2_line_info)
#define GPIO_V2_GET_LINE_IOCTL _IOWR(0xB4, 0x07, struct gpio_v2_line_request)
#define GPIO_V2_LINE_SET_CONFIG_IOCTL _IOWR(0xB4, 0x0D, struct gpio_v2_line_config)
#define GPIO_V2_LINE_GET_VALUES_IOCTL _IOWR(0xB4, 0x0E, struct gpio_v2_line_values)
#define GPIO_V2_LINE_SET_VALUES_IOCTL _IOWR(0xB4, 0x0F, struct gpio_v2_line_values)
#endif
#endif
