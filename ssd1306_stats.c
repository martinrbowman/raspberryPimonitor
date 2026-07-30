// SPDX-License-Identifier: GPL-2.0
/*
 * ssd1306_stats.c - SSD1306 128x64 OLED stats driver for Raspberry Pi 4
 *
 * Displays on I2C: IP, memory usage, CPU usage, CPU temperature.
 * Self-unloads if display not found (prevents hang on missing hardware).
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/version.h>
#include <linux/i2c.h>
#include <linux/delay.h>
#include <linux/workqueue.h>
#include <linux/slab.h>
#include <linux/mm.h>
#include <linux/sysinfo.h>
#include <linux/netdevice.h>
#include <linux/inetdevice.h>
#include <linux/thermal.h>
#include <linux/kernel_stat.h>
#include <linux/cpumask.h>
#include <linux/jiffies.h>
#include <linux/string.h>

#define DRV_NAME        "ssd1306_stats"
#define SSD1306_ADDR    0x3C
#define I2C_BUS         1       /* RPi4 GPIO I2C bus */

/* I2C control bytes */
#define CTRL_CMD        0x00
#define CTRL_DATA       0x40

/* Display geometry */
#define DISP_W          128
#define DISP_H          64
#define DISP_PAGES      (DISP_H / 8)   /* 8 */
#define FB_SIZE         (DISP_W * DISP_PAGES)   /* 1024 bytes */

/* 6x8 font: 5 pixel cols + 1 blank spacing */
#define FONT_W          6
#define FONT_H          8
#define COLS            (DISP_W / FONT_W)       /* 21 chars/line */

/* Stats refresh interval */
#define UPDATE_MS       2000

/* ---- 5-column font glyphs, ASCII 0x20–0x7E ---- */
static const u8 font5x7[][5] = {
	{0x00,0x00,0x00,0x00,0x00}, /* 0x20   */
	{0x00,0x00,0x5f,0x00,0x00}, /* 0x21 ! */
	{0x00,0x07,0x00,0x07,0x00}, /* 0x22 " */
	{0x14,0x7f,0x14,0x7f,0x14}, /* 0x23 # */
	{0x24,0x2a,0x7f,0x2a,0x12}, /* 0x24 $ */
	{0x23,0x13,0x08,0x64,0x62}, /* 0x25 % */
	{0x36,0x49,0x55,0x22,0x50}, /* 0x26 & */
	{0x00,0x05,0x03,0x00,0x00}, /* 0x27 ' */
	{0x00,0x1c,0x22,0x41,0x00}, /* 0x28 ( */
	{0x00,0x41,0x22,0x1c,0x00}, /* 0x29 ) */
	{0x14,0x08,0x3e,0x08,0x14}, /* 0x2a * */
	{0x08,0x08,0x3e,0x08,0x08}, /* 0x2b + */
	{0x00,0x50,0x30,0x00,0x00}, /* 0x2c , */
	{0x08,0x08,0x08,0x08,0x08}, /* 0x2d - */
	{0x00,0x60,0x60,0x00,0x00}, /* 0x2e . */
	{0x20,0x10,0x08,0x04,0x02}, /* 0x2f / */
	{0x3e,0x51,0x49,0x45,0x3e}, /* 0x30 0 */
	{0x00,0x42,0x7f,0x40,0x00}, /* 0x31 1 */
	{0x42,0x61,0x51,0x49,0x46}, /* 0x32 2 */
	{0x21,0x41,0x45,0x4b,0x31}, /* 0x33 3 */
	{0x18,0x14,0x12,0x7f,0x10}, /* 0x34 4 */
	{0x27,0x45,0x45,0x45,0x39}, /* 0x35 5 */
	{0x3c,0x4a,0x49,0x49,0x30}, /* 0x36 6 */
	{0x01,0x71,0x09,0x05,0x03}, /* 0x37 7 */
	{0x36,0x49,0x49,0x49,0x36}, /* 0x38 8 */
	{0x06,0x49,0x49,0x29,0x1e}, /* 0x39 9 */
	{0x00,0x36,0x36,0x00,0x00}, /* 0x3a : */
	{0x00,0x56,0x36,0x00,0x00}, /* 0x3b ; */
	{0x08,0x14,0x22,0x41,0x00}, /* 0x3c < */
	{0x14,0x14,0x14,0x14,0x14}, /* 0x3d = */
	{0x00,0x41,0x22,0x14,0x08}, /* 0x3e > */
	{0x02,0x01,0x51,0x09,0x06}, /* 0x3f ? */
	{0x32,0x49,0x79,0x41,0x3e}, /* 0x40 @ */
	{0x7e,0x11,0x11,0x11,0x7e}, /* 0x41 A */
	{0x7f,0x49,0x49,0x49,0x36}, /* 0x42 B */
	{0x3e,0x41,0x41,0x41,0x22}, /* 0x43 C */
	{0x7f,0x41,0x41,0x22,0x1c}, /* 0x44 D */
	{0x7f,0x49,0x49,0x49,0x41}, /* 0x45 E */
	{0x7f,0x09,0x09,0x09,0x01}, /* 0x46 F */
	{0x3e,0x41,0x49,0x49,0x7a}, /* 0x47 G */
	{0x7f,0x08,0x08,0x08,0x7f}, /* 0x48 H */
	{0x00,0x41,0x7f,0x41,0x00}, /* 0x49 I */
	{0x20,0x40,0x41,0x3f,0x01}, /* 0x4a J */
	{0x7f,0x08,0x14,0x22,0x41}, /* 0x4b K */
	{0x7f,0x40,0x40,0x40,0x40}, /* 0x4c L */
	{0x7f,0x02,0x04,0x02,0x7f}, /* 0x4d M */
	{0x7f,0x04,0x08,0x10,0x7f}, /* 0x4e N */
	{0x3e,0x41,0x41,0x41,0x3e}, /* 0x4f O */
	{0x7f,0x09,0x09,0x09,0x06}, /* 0x50 P */
	{0x3e,0x41,0x51,0x21,0x5e}, /* 0x51 Q */
	{0x7f,0x09,0x19,0x29,0x46}, /* 0x52 R */
	{0x46,0x49,0x49,0x49,0x31}, /* 0x53 S */
	{0x01,0x01,0x7f,0x01,0x01}, /* 0x54 T */
	{0x3f,0x40,0x40,0x40,0x3f}, /* 0x55 U */
	{0x1f,0x20,0x40,0x20,0x1f}, /* 0x56 V */
	{0x3f,0x40,0x38,0x40,0x3f}, /* 0x57 W */
	{0x63,0x14,0x08,0x14,0x63}, /* 0x58 X */
	{0x07,0x08,0x70,0x08,0x07}, /* 0x59 Y */
	{0x61,0x51,0x49,0x45,0x43}, /* 0x5a Z */
	{0x00,0x7f,0x41,0x41,0x00}, /* 0x5b [ */
	{0x02,0x04,0x08,0x10,0x20}, /* 0x5c \ */
	{0x00,0x41,0x41,0x7f,0x00}, /* 0x5d ] */
	{0x04,0x02,0x01,0x02,0x04}, /* 0x5e ^ */
	{0x40,0x40,0x40,0x40,0x40}, /* 0x5f _ */
	{0x00,0x01,0x02,0x04,0x00}, /* 0x60 ` */
	{0x20,0x54,0x54,0x54,0x78}, /* 0x61 a */
	{0x7f,0x48,0x44,0x44,0x38}, /* 0x62 b */
	{0x38,0x44,0x44,0x44,0x20}, /* 0x63 c */
	{0x38,0x44,0x44,0x48,0x7f}, /* 0x64 d */
	{0x38,0x54,0x54,0x54,0x18}, /* 0x65 e */
	{0x08,0x7e,0x09,0x01,0x02}, /* 0x66 f */
	{0x0c,0x52,0x52,0x52,0x3e}, /* 0x67 g */
	{0x7f,0x08,0x04,0x04,0x78}, /* 0x68 h */
	{0x00,0x44,0x7d,0x40,0x00}, /* 0x69 i */
	{0x20,0x40,0x44,0x3d,0x00}, /* 0x6a j */
	{0x7f,0x10,0x28,0x44,0x00}, /* 0x6b k */
	{0x00,0x41,0x7f,0x40,0x00}, /* 0x6c l */
	{0x7c,0x04,0x18,0x04,0x78}, /* 0x6d m */
	{0x7c,0x08,0x04,0x04,0x78}, /* 0x6e n */
	{0x38,0x44,0x44,0x44,0x38}, /* 0x6f o */
	{0x7c,0x14,0x14,0x14,0x08}, /* 0x70 p */
	{0x08,0x14,0x14,0x18,0x7c}, /* 0x71 q */
	{0x7c,0x08,0x04,0x04,0x08}, /* 0x72 r */
	{0x48,0x54,0x54,0x54,0x20}, /* 0x73 s */
	{0x04,0x3f,0x44,0x40,0x20}, /* 0x74 t */
	{0x3c,0x40,0x40,0x40,0x3c}, /* 0x75 u */
	{0x1c,0x20,0x40,0x20,0x1c}, /* 0x76 v */
	{0x3c,0x40,0x30,0x40,0x3c}, /* 0x77 w */
	{0x44,0x28,0x10,0x28,0x44}, /* 0x78 x */
	{0x0c,0x50,0x50,0x50,0x3c}, /* 0x79 y */
	{0x44,0x64,0x54,0x4c,0x44}, /* 0x7a z */
	{0x00,0x08,0x36,0x41,0x00}, /* 0x7b { */
	{0x00,0x00,0x7f,0x00,0x00}, /* 0x7c | */
	{0x00,0x41,0x36,0x08,0x00}, /* 0x7d } */
	{0x10,0x08,0x08,0x10,0x08}, /* 0x7e ~ */
};

/* Module-level state */
static struct i2c_client *disp_client;
static struct i2c_client *detected_client;
static u8 fb[FB_SIZE];
static struct delayed_work disp_work;
static u64 cpu_prev_idle, cpu_prev_total;

/* ---- framebuffer helpers ---- */

static void fb_clear(void)
{
	memset(fb, 0, FB_SIZE);
}

static void fb_putchar(int col, int page, char c)
{
	int i;
	const u8 *glyph;

	if (c < 0x20 || c > 0x7e)
		c = '?';
	glyph = font5x7[(u8)c - 0x20];

	for (i = 0; i < 5; i++)
		fb[page * DISP_W + col * FONT_W + i] = glyph[i];
	fb[page * DISP_W + col * FONT_W + 5] = 0x00;
}

static void fb_puts(int col, int page, const char *s)
{
	while (*s && col < COLS)
		fb_putchar(col++, page, *s++);
}

/* ---- SSD1306 I2C helpers ---- */

static int ssd1306_send(const u8 *buf, size_t len)
{
	return i2c_master_send(disp_client, buf, len) < 0 ? -EIO : 0;
}

static int ssd1306_flush(void)
{
	/* horizontal addressing: set full column+page window then blast data */
	static const u8 window[] = {
		CTRL_CMD,
		0x21, 0x00, 0x7f,       /* column 0–127 */
		0x22, 0x00, 0x07,       /* page 0–7 */
	};
	u8 page_buf[DISP_W + 1];
	int page, ret;

	ret = ssd1306_send(window, sizeof(window));
	if (ret)
		return ret;

	page_buf[0] = CTRL_DATA;
	for (page = 0; page < DISP_PAGES; page++) {
		memcpy(page_buf + 1, fb + page * DISP_W, DISP_W);
		ret = ssd1306_send(page_buf, sizeof(page_buf));
		if (ret)
			return ret;
	}
	return 0;
}

static int ssd1306_init_hw(void)
{
	static const u8 init[] = {
		CTRL_CMD,
		0xae,           /* display off */
		0xd5, 0x80,     /* clock divide ratio */
		0xa8, 0x3f,     /* multiplex ratio 63 (64 rows) */
		0xd3, 0x00,     /* display offset 0 */
		0x40,           /* start line 0 */
		0x8d, 0x14,     /* charge pump enable */
		0x20, 0x00,     /* horizontal addressing mode */
		0xa1,           /* segment remap */
		0xc8,           /* COM scan direction remapped */
		0xda, 0x12,     /* COM pins hardware config */
		0x81, 0xcf,     /* contrast */
		0xd9, 0xf1,     /* pre-charge period */
		0xdb, 0x40,     /* VCOMH deselect level */
		0xa4,           /* output follows RAM */
		0xa6,           /* normal display (not inverted) */
		0xaf,           /* display on */
	};
	return ssd1306_send(init, sizeof(init));
}

/* ---- stats collectors ---- */

static void get_ip_str(char *buf, size_t len)
{
	struct net_device *dev;
	struct in_device *in_dev;
	struct in_ifaddr *ifa;
	__be32 addr = 0;

	rcu_read_lock();
	for_each_netdev_rcu(&init_net, dev) {
		if (dev->flags & IFF_LOOPBACK)
			continue;
		if (!(dev->flags & IFF_UP))
			continue;
		in_dev = rcu_dereference(dev->ip_ptr);
		if (!in_dev)
			continue;
		in_dev_for_each_ifa_rcu(ifa, in_dev) {
			addr = ifa->ifa_local;
			break;
		}
		if (addr)
			break;
	}
	rcu_read_unlock();

	if (addr)
		snprintf(buf, len, "IP: %pI4", &addr);
	else
		strscpy(buf, "IP: none", len);
}

static void get_mem_str(char *buf, size_t len)
{
	struct sysinfo si;
	unsigned long total_mb, used_mb;

	si_meminfo(&si);
	total_mb = (si.totalram * si.mem_unit) >> 20;
	used_mb  = total_mb - ((si.freeram * si.mem_unit) >> 20);
	snprintf(buf, len, "Mem: %lu/%luMB", used_mb, total_mb);
}

static void get_cpu_str(char *buf, size_t len)
{
	u64 idle = 0, total = 0, diff_idle, diff_total;
	int cpu, pct;

	for_each_possible_cpu(cpu) {
		struct kernel_cpustat *kcs = &kcpustat_cpu(cpu);

		idle  += kcs->cpustat[CPUTIME_IDLE]
		       + kcs->cpustat[CPUTIME_IOWAIT];
		total += kcs->cpustat[CPUTIME_USER]
		       + kcs->cpustat[CPUTIME_NICE]
		       + kcs->cpustat[CPUTIME_SYSTEM]
		       + kcs->cpustat[CPUTIME_IDLE]
		       + kcs->cpustat[CPUTIME_IOWAIT]
		       + kcs->cpustat[CPUTIME_IRQ]
		       + kcs->cpustat[CPUTIME_SOFTIRQ]
		       + kcs->cpustat[CPUTIME_STEAL];
	}

	diff_idle  = idle  - cpu_prev_idle;
	diff_total = total - cpu_prev_total;
	cpu_prev_idle  = idle;
	cpu_prev_total = total;

	pct = diff_total ? (int)((diff_total - diff_idle) * 100 / diff_total) : 0;
	snprintf(buf, len, "CPU: %d%%", pct);
}

static void get_temp_str(char *buf, size_t len)
{
	struct thermal_zone_device *tz;
	int temp = 0, ret;

	tz = thermal_zone_get_zone_by_name("cpu-thermal");
	if (IS_ERR(tz))
		tz = thermal_zone_get_zone_by_name("bcm2711-thermal");
	if (IS_ERR(tz)) {
		strscpy(buf, "Temp: N/A", len);
		return;
	}
	ret = thermal_zone_get_temp(tz, &temp);
	if (ret) {
		strscpy(buf, "Temp: err", len);
		return;
	}
	snprintf(buf, len, "Temp: %d.%dC", temp / 1000, (temp % 1000) / 100);
}

/* ---- periodic update work ---- */

static void display_update(struct work_struct *work)
{
	char line[COLS + 1];

	fb_clear();

	get_ip_str(line, sizeof(line));
	fb_puts(0, 0, line);

	get_mem_str(line, sizeof(line));
	fb_puts(0, 2, line);

	get_cpu_str(line, sizeof(line));
	fb_puts(0, 4, line);

	get_temp_str(line, sizeof(line));
	fb_puts(0, 6, line);

	ssd1306_flush();
	schedule_delayed_work(&disp_work, msecs_to_jiffies(UPDATE_MS));
}

/* ---- I2C driver ---- */

static int ssd1306_probe(struct i2c_client *client)
{
	u8 probe_buf[] = {CTRL_CMD, 0xae};  /* display-off: harmless write */
	int ret;

	ret = i2c_master_send(client, probe_buf, sizeof(probe_buf));
	if (ret < 0) {
		dev_err(&client->dev, "no SSD1306 at 0x%02x\n", client->addr);
		return -ENODEV;
	}

	disp_client = client;

	ret = ssd1306_init_hw();
	if (ret) {
		dev_err(&client->dev, "init failed: %d\n", ret);
		disp_client = NULL;
		return ret;
	}

	fb_clear();
	INIT_DELAYED_WORK(&disp_work, display_update);
	schedule_delayed_work(&disp_work, 0);

	dev_info(&client->dev, "SSD1306 stats display ready\n");
	return 0;
}

static void ssd1306_remove(struct i2c_client *client)
{
	u8 off[] = {CTRL_CMD, 0xae};

	cancel_delayed_work_sync(&disp_work);
	fb_clear();
	ssd1306_flush();
	i2c_master_send(client, off, sizeof(off));
	disp_client = NULL;
}

static const struct i2c_device_id ssd1306_id[] = {
	{ DRV_NAME, 0 },
	{ }
};
MODULE_DEVICE_TABLE(i2c, ssd1306_id);

static const struct of_device_id ssd1306_of_match[] = {
	{ .compatible = "solomon,ssd1306fb" },
	{ .compatible = DRV_NAME },
	{ }
};
MODULE_DEVICE_TABLE(of, ssd1306_of_match);

static struct i2c_driver ssd1306_driver = {
	.driver = {
		.name           = DRV_NAME,
		.of_match_table = ssd1306_of_match,
	},
	.probe    = ssd1306_probe,
	.remove   = ssd1306_remove,
	.id_table = ssd1306_id,
};

/* ---- module init/exit with display detection ---- */

static int __init ssd1306_mod_init(void)
{
	struct i2c_adapter *adap;
	struct i2c_board_info info = {
		I2C_BOARD_INFO(DRV_NAME, SSD1306_ADDR),
	};
	int ret;

	adap = i2c_get_adapter(I2C_BUS);
	if (!adap) {
		pr_err(DRV_NAME ": I2C bus %d not available\n", I2C_BUS);
		return -ENODEV;
	}

	ret = i2c_add_driver(&ssd1306_driver);
	if (ret) {
		i2c_put_adapter(adap);
		return ret;
	}

	detected_client = i2c_new_client_device(adap, &info);
	i2c_put_adapter(adap);

	if (IS_ERR(detected_client)) {
		detected_client = NULL;
		i2c_del_driver(&ssd1306_driver);
		pr_err(DRV_NAME ": failed to register I2C device\n");
		return -ENODEV;
	}

	/* probe() sets disp_client on success */
	if (!disp_client) {
		i2c_unregister_device(detected_client);
		detected_client = NULL;
		i2c_del_driver(&ssd1306_driver);
		pr_err(DRV_NAME ": no display found, unloading\n");
		return -ENODEV;
	}

	return 0;
}

static void __exit ssd1306_mod_exit(void)
{
	if (detected_client)
		i2c_unregister_device(detected_client);
	i2c_del_driver(&ssd1306_driver);
}

module_init(ssd1306_mod_init);
module_exit(ssd1306_mod_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Martin Bowman");
MODULE_DESCRIPTION("SSD1306 OLED system stats display for Raspberry Pi 4");
