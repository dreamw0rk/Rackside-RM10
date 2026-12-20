// SPDX-License-Identifier: GPL-2.0
/* Run real configure, divider selection and analog writes without hardware. */
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
#define HZ_PER_MHZ 1000000ULL
#define BIT(n) (1U << (n))
#define GENMASK(h, l) ((BIT((h) + 1) - 1) & ~(BIT(l) - 1))
#include "phy-regs.inc"

struct phy_configure_opts_mipi_dphy { unsigned lanes; u64 hs_clk_rate; };
union phy_configure_opts { struct phy_configure_opts_mipi_dphy mipi_dphy; };
struct device { const char *of_node; };
struct inno_dsidphy_plat_data {
	const struct inno_video_phy_reg *phy_reg;
	enum phy_max_rate max_rate;
};
struct inno_dsidphy {
	struct device *dev;
	const struct inno_dsidphy_plat_data *pdata;
	void *phy_base;
	u64 ref_clk;
	struct phy_configure_opts_mipi_dphy dphy_cfg;
	struct { u8 prediv; u16 fbdiv; bool lowfre_en; u8 postdiv; u64 rate; } pll;
};
struct phy { struct inno_dsidphy *driver; };
enum phy_mode { PHY_MODE_MIPI_DPHY };
#define REGISTER_PART_ANALOG 0
#define phy_get_drvdata(p) ((p)->driver)
#define phy_get_mode(p) PHY_MODE_MIPI_DPHY
#define phy_mipi_dphy_config_validate(p) 0
#define dev_dbg(...) ((void)0)
#define clk_get_rate(c) (c)
#define of_device_is_compatible(node, name) (!strcmp(node, name))
#define readl(addr) (*(u32 *)(addr))
#define writel(v, addr) (*(u32 *)(addr) = (v))
#define DIV64_U64_ROUND_UP(x, y) (((x) + (y) - 1) / (y))
#define div64_ul(x, y) ((x) / (y))
#define abs(x) llabs((long long)(x))
#include "phy-code.inc"

int main(void)
{
	const struct inno_dsidphy_plat_data data = { &inno_video_phy_reg_8bits, MAX_2_5GHZ };
	struct device dev = { "rockchip,rv1126b-dsi-dphy" };
	u32 regs[256] = {0};
	struct inno_dsidphy d = {
		.dev = &dev, .pdata = &data, .phy_base = regs, .ref_clk = 24 * HZ_PER_MHZ,
	};
	struct phy phy = { &d };
	union phy_configure_opts opts = { .mipi_dphy = { 1, 456 * HZ_PER_MHZ } };

	/* Poison the alias and alternate modes to detect stale divider state. */
	for (int i = 0; i < 4; ++i) {
		opts.mipi_dphy.lanes = i % 2 ? 1 : 2;
		regs[0x0a] = 0x9f;
		assert(inno_dsidphy_configure(&phy, &opts) == 0);
		assert(opts.mipi_dphy.hs_clk_rate == 456 * HZ_PER_MHZ);
		if (opts.mipi_dphy.lanes != 1) {
			assert(d.pll.fbdiv == 76 && d.pll.postdiv == 2);
			continue;
		}
		inno_mipi_dphy_max_2_5ghz_pll_enable(&d);
		assert((regs[3] & 0x3f) == 1 && regs[4] == 38);
		assert((regs[8] & BIT(5)) && regs[0x0a] == 0x9f);
		assert(d.ref_clk * regs[4] / 2 == opts.mipi_dphy.hs_clk_rate);
	}
	dev.of_node = "rockchip,rv1126-dsi-dphy";
	assert(inno_dsidphy_configure(&phy, &opts) == 0);
	assert(d.pll.fbdiv == 76 && d.pll.postdiv == 2);
	puts("RM10 DSI: 456 Mbps, fixed /2, no aliased POSTDIV write, mode changes OK");
	return 0;
}
