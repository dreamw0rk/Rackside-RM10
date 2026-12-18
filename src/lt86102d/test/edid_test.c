/* Offline test of the EDID policy with EDIDs captured from the RM10 (capture chip and a 4K monitor). */
#define LT86102D_TEST
#include "../lt86102d.c"

static int hex(const char *s, uint8_t *out)
{
	int n = 0;
	for (; s[0] && s[1]; s += 2)
		sscanf(s, "%2hhx", &out[n++]);
	return n;
}

/* find_ext on the CEA block of an EDID. */
static const struct cea_block *find_ext_in(const uint8_t edid[256], uint8_t ext)
{
	static struct cea c;
	cea_parse(edid + 128, &c);
	return find_ext(&c, ext);
}

static int load(const char *path, uint8_t *out)
{
	char buf[1024]; FILE *f = fopen(path, "r");
	if (!f || !fgets(buf, sizeof(buf), f)) return -1;
	fclose(f);
	buf[strcspn(buf, "\n")] = 0;
	return hex(buf, out);
}

static void dump(const char *name, const uint8_t *e)
{
	printf("%s\n", name);
	for (int i = 0; i < 256; i += 32) {
		for (int j = 0; j < 32; j++) printf("%02x", e[i + j]);
		printf("\n");
	}
}

/* True when the HDMI VSDB of the EDID's CEA block declares any deep colour (DC_48, 36, 30 bit, Y444). */
static bool deep_colour(const uint8_t edid[256])
{
	struct cea c;
	cea_parse(edid + 128, &c);
	for (int n = 0; n < c.nblocks; n++)
		if (is_hdmi_vsdb(&c.b[n]) && c.b[n].len >= 6 && (c.b[n].data[5] & 0x78))
			return true;
	return false;
}

int main(int argc, char **argv)
{
	uint8_t cap[256], mon[256], ref[256], out[256];
	if (argc != 4) { puts("usage: edid_test capture.hex monitor.hex expected.hex"); return 2; }
	if (load(argv[1], cap) != 256 || load(argv[2], mon) != 256 || load(argv[3], ref) != 256) { puts("load"); return 1; }
	int fails = 0;
	if (memcmp(cap, known_capture, 256)) { puts("embedded capture fixture differs"); fails++; }
	printf("capture chip takes 4K30: %d\n", sink_takes_4k30(cap, 2));
	printf("monitor takes 4K30: %d\n", sink_takes_4k30(mon, 2));
	if (!sink_takes_4k30(mon, 2)) fails++;
	if (build_rx_edid(cap, true, NULL, out, NULL) || memcmp(out, ref, 256)) { puts("4K EDID differs from the one tested on the Mac"); dump("got", out); fails++; }
	else puts("4K EDID matches the one tested on the Mac");
	{
		struct cea q;
		uint8_t normal[256], again[256];
		offer_qhd = true;
		if (build_rx_edid(cap, true, NULL, out, NULL) ||
		    !block_sum_ok(out + 128) || memcmp(out, ref, 128))
			{ puts("QHD changed preferred timing or checksum"); fails++; }
		cea_parse(out + 128, &q);
		const uint8_t *d = q.dtd[0];
		if (q.ndtd != 1 || dtd_khz(d) != 241500 || dtd_hactive(d) != 2560 ||
		    dtd_vactive(d) != 1440 || d[3] != 160 || d[6] != 41 || d[17] != 0x1a)
			{ puts("bad QHD descriptor"); fails++; }
		if (build_rx_edid(out, true, NULL, again, NULL) || memcmp(out, again, 256))
			{ puts("duplicate QHD timing"); fails++; }
		prefer_qhd = true;
		if (build_rx_edid(cap, true, NULL, out, NULL) ||
		    !block_sum_ok(out) || !block_sum_ok(out + 128) ||
		    !(out[24] & 2) || dtd_khz(out + 54) != 241500 ||
		    dtd_hactive(out + 54) != 2560 || dtd_vactive(out + 54) != 1440 ||
		    memcmp(out + 72, cap + 72, 54))
			{ puts("bad preferred QHD or lost fallback"); fails++; }
		cea_parse(out + 128, &q);
		if (q.ndtd != 1 || memcmp(q.dtd[0], cap + 54, 18) ||
		    build_rx_edid(out, true, NULL, again, NULL) || memcmp(out, again, 256))
			{ puts("preferred QHD lost original timing or duplicated DTD"); fails++; }
		for (int monitor = 0; monitor < 2; ++monitor) {
			offer_qhd = false;
			int err = build_rx_edid(cap, monitor, monitor ? mon : NULL, normal, NULL);
			offer_qhd = true;
			if (err || build_rx_edid(cap, monitor, monitor ? mon : NULL, again, NULL) ||
			    memcmp(normal, again, 256))
				{ puts("QHD escaped headless mode"); fails++; }
		}
		for (int mac = 0; mac < 2; ++mac) {
			aspect_mode = mac ? 'M' : 'W';
			const uint8_t *p = out + 54;
			if (build_rx_edid(cap, true, NULL, out, NULL) ||
			    !block_sum_ok(out) || !block_sum_ok(out + 128) ||
			    dtd_hactive(p) != (mac ? 2304 : 1920) || dtd_vactive(p) != (mac ? 1440 : 1200) ||
			    dtd_khz(p) != (mac ? 218750 : 154000) || p[3] != 160 || p[6] != (mac ? 41 : 35) ||
			    p[10] != 0x36 || memcmp(out + 72, cap + 72, 54) ||
			    build_rx_edid(out, true, NULL, again, NULL) || memcmp(out, again, 256))
				{ puts("bad 16:10 descriptor"); fails++; }
			if (build_rx_edid(cap, true, mon, again, NULL) || memcmp(normal, again, 256))
				{ puts("16:10 overrode a monitor"); fails++; }
		}
		aspect_mode = 'U';
		const uint8_t *u = out + 54;
		if (build_rx_edid(cap, true, NULL, out, NULL) ||
		    !block_sum_ok(out) || !block_sum_ok(out + 128) ||
		    dtd_hactive(u) != 3440 || dtd_vactive(u) != 1440 ||
		    dtd_khz(u) != 212260 || u[3] != 160 || u[6] != 34 ||
		    u[10] != 0x3a || u[17] != 0x1a || memcmp(out + 72, cap + 72, 54) ||
		    build_rx_edid(out, true, NULL, again, NULL) || memcmp(out, again, 256))
			{ puts("bad ultrawide descriptor"); fails++; }
		if (build_rx_edid(cap, true, mon, again, NULL) || memcmp(normal, again, 256))
			{ puts("ultrawide overrode a monitor"); fails++; }
		aspect_mode = 0;
		offer_qhd = prefer_qhd = false;
	}
	if (build_rx_edid(cap, false, NULL, out, NULL)) { puts("1080p build failed"); fails++; }
	else {
		dump("1080p EDID", out);
		if (!block_sum_ok(out) || !block_sum_ok(out + 128)) { puts("bad checksum"); fails++; }
		if (dtd_khz(out + 0x36) > 165000) { puts("preferred timing above 165 MHz"); fails++; }
		if (sink_takes_4k30(out, 2)) { puts("1080p EDID still offers 4K30"); fails++; }
	}
	/* HDR: the monitor's HDR and colorimetry blocks pass to the computer, its deep colour does not. */
	bool hdr = false;
	if (build_rx_edid(cap, true, mon, out, &hdr) || !hdr) { puts("HDR not passed with the HDR monitor"); fails++; }
	else {
		struct cea c, r;
		cea_parse(out + 128, &c);
		cea_parse(ref + 128, &r);
		const struct cea_block *h = find_ext(&c, 0x06), *k = find_ext(&c, 0x05);
		static const uint8_t want_h[] = { 0x06, 0x05, 0x01, 0x67, 0x4f, 0x02 }, want_k[] = { 0x05, 0xc3, 0x01 };
		int vsdb = -1;
		for (int n = 0; n < c.nblocks; n++)
			if (is_hdmi_vsdb(&c.b[n])) vsdb = n;
		if (!h || h->len != 6 || memcmp(h->data, want_h, 6)) { puts("HDR block wrong"); fails++; }
		if (!k || k->len != 3 || memcmp(k->data, want_k, 3)) { puts("colorimetry block wrong"); fails++; }
		if (vsdb < 0) { puts("no HDMI VSDB"); fails++; }
		else if (c.b[vsdb].len >= 6 && (c.b[vsdb].data[5] & 0x78)) { puts("deep colour declared"); fails++; }
		if (c.ndtd != r.ndtd) { puts("HDR pushed out a timing"); fails++; }
		if (!block_sum_ok(out + 128) || memcmp(out, ref, 128)) { puts("HDR broke a block"); fails++; }
		if (sink_takes_4k30(out, 2) != sink_takes_4k30(ref, 2)) { puts("HDR changed 4K30"); fails++; }
	}
	if (build_rx_edid(cap, false, mon, out, &hdr) || !hdr || !block_sum_ok(out + 128)) { puts("HDR at 1080p failed"); fails++; }
	else if (deep_colour(out)) { puts("deep colour declared at 1080p"); fails++; }
	/* A monitor whose HDR or colorimetry block is not the size CTA-861 gives is a monitor without HDR. */
	{
		static const struct { uint8_t ext, len; const char *what; } bad_blocks[] = {
			{ 0x06, 2, "HDR block too short" }, { 0x06, 1, "HDR block with only its tag" },
			{ 0x05, 2, "colorimetry block too short" }, { 0x05, 1, "colorimetry block with only its tag" },
		};
		for (size_t t = 0; t < sizeof(bad_blocks) / sizeof(bad_blocks[0]); t++) {
			uint8_t m2[256];
			memcpy(m2, mon, 256);
			struct cea mc;
			cea_parse(m2 + 128, &mc);
			struct cea_block *b = (struct cea_block *)find_ext(&mc, bad_blocks[t].ext);
			if (!b) { puts("fixture has no block to make wrong"); fails++; continue; }
			while (b->len < bad_blocks[t].len)
				b->data[b->len++] = 0xff;
			b->len = bad_blocks[t].len;
			if (cea_build(&mc, m2 + 128)) { printf("fixture does not fit: %s\n", bad_blocks[t].what); fails++; continue; }
			for (int k = 0; k < 2; k++) {
				hdr = true;
				if (build_rx_edid(cap, k == 0, m2, out, &hdr) || hdr || !block_sum_ok(out + 128) ||
				    find_ext_in(out, 0x06) || find_ext_in(out, 0x05)) {
					printf("HDR offered with a malformed monitor block: %s\n", bad_blocks[t].what); fails++;
				}
			}
		}
		/* Sizes that pass: HDR 3 to 6 as they are, longer cut to 6; colorimetry 3, longer cut to 3. Only the
		   monitor's own first bytes reach the computer, never the bytes past the defined ones. */
		static const struct { uint8_t ext, len, want; } good_blocks[] = {
			{ 0x06, 3, 3 }, { 0x06, 4, 4 }, { 0x06, 5, 5 }, { 0x06, 6, 6 }, { 0x06, 7, 6 }, { 0x06, 8, 6 }, { 0x06, 31, 6 },
			{ 0x05, 3, 3 }, { 0x05, 4, 3 }, { 0x05, 31, 3 },
		};
		for (size_t t = 0; t < sizeof(good_blocks) / sizeof(good_blocks[0]); t++) {
			uint8_t m2[256];
			memcpy(m2, mon, 256);
			struct cea mc;
			cea_parse(m2 + 128, &mc);
			struct cea_block *b = (struct cea_block *)find_ext(&mc, good_blocks[t].ext);
			if (!b) { puts("fixture has no block to resize"); fails++; continue; }
			while (b->len < good_blocks[t].len)
				b->data[b->len++] = 0xa5;
			b->len = good_blocks[t].len;
			uint8_t first[31];
			memcpy(first, b->data, sizeof(first));
			if (cea_build(&mc, m2 + 128)) { printf("fixture does not fit: ext %02x len %d\n", good_blocks[t].ext, good_blocks[t].len); fails++; continue; }
			hdr = false;
			if (build_rx_edid(cap, true, m2, out, &hdr) || !hdr || !block_sum_ok(out + 128)) {
				printf("block refused: ext %02x len %d\n", good_blocks[t].ext, good_blocks[t].len); fails++; continue;
			}
			const struct cea_block *o = find_ext_in(out, good_blocks[t].ext);
			if (good_blocks[t].ext == 0x06 && good_blocks[t].want > 1)
				first[1] &= 0x05; /* only SDR and PQ pass */
			if (!o || o->len != good_blocks[t].want || memcmp(o->data, first, good_blocks[t].want)) {
				printf("block not copied as the monitor's first bytes: ext %02x len %d\n", good_blocks[t].ext, good_blocks[t].len); fails++;
			}
		}
		/* EOTF byte: only SDR (bit 0) and PQ (bit 2) pass, never HLG; no PQ is a monitor without HDR. */
		static const struct { uint8_t eotf, want; } eotfs[] = {
			{ 0x0d, 0x05 }, { 0x0f, 0x05 }, { 0x05, 0x05 }, { 0x04, 0x04 }, { 0x0c, 0x04 }, { 0x06, 0x04 },
			{ 0x08, 0 }, { 0x09, 0 }, { 0x03, 0 }, { 0x02, 0 }, { 0x01, 0 }, { 0x00, 0 },
		};
		for (size_t t = 0; t < sizeof(eotfs) / sizeof(eotfs[0]); t++) {
			uint8_t m2[256];
			memcpy(m2, mon, 256);
			struct cea mc;
			cea_parse(m2 + 128, &mc);
			struct cea_block *b = (struct cea_block *)find_ext(&mc, 0x06);
			if (!b || b->len < 3) { puts("fixture has no HDR block"); fails++; continue; }
			b->data[1] = eotfs[t].eotf;
			if (cea_build(&mc, m2 + 128)) { puts("fixture does not fit: EOTF"); fails++; continue; }
			hdr = false;
			int r = build_rx_edid(cap, true, m2, out, &hdr);
			const struct cea_block *o = find_ext_in(out, 0x06);
			if (r || !block_sum_ok(out + 128) || (eotfs[t].want ? !hdr || !o || o->data[1] != eotfs[t].want : hdr || o)) {
				printf("EOTF 0x%02x not passed as 0x%02x\n", eotfs[t].eotf, eotfs[t].want); fails++;
			}
		}
		/* HDR with no colorimetry block in the monitor: HDR is passed, and no colorimetry appears. */
		{
			uint8_t m2[256];
			memcpy(m2, mon, 256);
			struct cea mc;
			cea_parse(m2 + 128, &mc);
			for (int n = 0; n < mc.nblocks; n++)
				if (mc.b[n].tag == 0xe0 && mc.b[n].data[0] == 0x05) {
					memmove(&mc.b[n], &mc.b[n + 1], (size_t)(mc.nblocks - n - 1) * sizeof(mc.b[0]));
					mc.nblocks--;
					break;
				}
			hdr = false;
			if (find_ext(&mc, 0x05) || cea_build(&mc, m2 + 128) || build_rx_edid(cap, true, m2, out, &hdr) || !hdr ||
			    !find_ext_in(out, 0x06) || find_ext_in(out, 0x05) || !block_sum_ok(out + 128)) {
				puts("HDR without a colorimetry block wrong"); fails++;
			}
		}
	}
	/* A capture chip firmware that declares deep colour itself: removed too, at 4K and at 1080p. */
	{
		uint8_t cap_dc[256];
		memcpy(cap_dc, cap, 256);
		struct cea cc;
		cea_parse(cap_dc + 128, &cc);
		for (int n = 0; n < cc.nblocks; n++)
			if (is_hdmi_vsdb(&cc.b[n])) {
				while (cc.b[n].len < 6)
					cc.b[n].data[cc.b[n].len++] = 0;
				cc.b[n].data[5] |= 0x78;
			}
		if (cea_build(&cc, cap_dc + 128)) { puts("could not build the deep colour fixture"); fails++; }
		if (!deep_colour(cap_dc)) { puts("deep colour fixture has no deep colour"); fails++; }
		for (int k = 0; k < 2; k++)
			if (build_rx_edid(cap_dc, k == 0, mon, out, &hdr) || deep_colour(out)) {
				printf("capture chip's deep colour passed (%s)\n", k == 0 ? "4K" : "1080p");
				fails++;
			}
	}
	if (build_rx_edid(cap, true, cap, out, &hdr) || hdr || memcmp(out, ref, 256)) { puts("HDR offered for a monitor without it"); fails++; }

	/* The monitor's identity and colours. */
	memcpy(out, ref, 256);
	apply_monitor(out, mon);
	{
		int at = -1;
		for (int i = 0x36; i <= 0x6c; i += 18)
			if (!out[i] && !out[i + 1] && out[i + 3] == 0xfc) at = i;
		if (memcmp(out + 8, mon + 8, 10) || out[0x17] != mon[0x17] || memcmp(out + 0x19, mon + 0x19, 10)) {
			puts("monitor identity or colours not copied"); fails++;
		}
		if (at < 0 || memcmp(out + at + 5, "AORUS FO32U2P", 13)) { puts("monitor name not copied"); fails++; }
		if (!block_sum_ok(out) || memcmp(out + 128, ref + 128, 128) || memcmp(out + 0x36, ref + 0x36, 18)) {
			puts("monitor copy broke the EDID or its timings"); fails++;
		}
	}

	/* A monitor name that is not text (a control character, bytes after the padding, no text) is not copied:
	   the computer keeps the capture chip's own name. */
	{
		static const struct { uint8_t raw[13]; bool ok; const char *want; } names[] = {
			{ { 'A', 'c', 'm', 'e', 0x0a, ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ' }, true, "Acme\n        " },
			{ { 'P', 'M', '-', '1', '6', 0x0a, 0, 0, 0, 0, 0, 0, 0 }, true, "PM-16\n       " },
			{ { 'A', 'c', 0x1b, 'e', 0x0a, ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ' }, false, NULL },
			{ { 'A', 'c', 'm', 'e', 0x80, ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ' }, false, NULL },
			{ { 'A', 'c', 'm', 'e', 0x0a, 'x', ' ', ' ', ' ', ' ', ' ', ' ', ' ' }, false, NULL },
			{ { 0x0a, ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ' }, false, NULL },
			{ { 'P', 'M', '-', '1', '6', 0, 0, 0, 0, 0, 0, 0, 0 }, true, "PM-16\n       " },
			{ { 'A', 'c', 'm', 'e', 0, 0, ' ', ' ', ' ', ' ', ' ', ' ', ' ' }, true, "Acme\n        " },
			{ { 'A', 'c', 'm', 'e', 0, 'x', ' ', ' ', ' ', ' ', ' ', ' ', ' ' }, false, NULL },
			{ { ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ' }, false, NULL },
			{ { ' ', 0x0a, ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ' }, false, NULL },
			{ { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, false, NULL },
			{ { 'T', 'h', 'i', 'r', 't', 'e', 'e', 'n', ' ', 'c', 'h', 'a', 'r' }, true, "Thirteen char" },
		};
		for (size_t t = 0; t < sizeof(names) / sizeof(names[0]); t++) {
			uint8_t m2[256], e2[256];
			memcpy(m2, mon, 256);
			memcpy(e2, ref, 256);
			int at = -1, to = -1;
			for (int i = 0x36; i <= 0x6c; i += 18) {
				if (!m2[i] && !m2[i + 1] && m2[i + 3] == 0xfc) at = i;
				if (!e2[i] && !e2[i + 1] && e2[i + 3] == 0xfc) to = i;
			}
			if (at < 0 || to < 0) { puts("fixture has no monitor name"); fails++; break; }
			memcpy(m2 + at + 5, names[t].raw, 13);
			apply_monitor(e2, m2);
			bool same_as_chip = !memcmp(e2 + to + 5, ref + to + 5, 13);
			if (names[t].ok ? memcmp(e2 + to + 5, names[t].want, 13) : !same_as_chip) {
				printf("monitor name case %zu wrong\n", t); fails++;
			}
			if (!block_sum_ok(e2)) { printf("monitor name case %zu broke the checksum\n", t); fails++; }
		}
	}

	printf("%s\n", fails ? "FAIL" : "PASS");
	return fails != 0;
}
