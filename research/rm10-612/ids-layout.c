// SPDX-License-Identifier: GPL-2.0
#include <stdint.h>
#include <stddef.h>
#include "vepu511_common.h"
#define CHECK_LAYOUT(t,member,base,expected) _Static_assert(offsetof(t,member)+(base)==(expected), #member)
CHECK_LAYOUT(Vepu511ControlCfg, enc_clr, VEPU511_CTL_OFFSET, 0x14);
CHECK_LAYOUT(Vepu511ControlCfg, int_clr, VEPU511_CTL_OFFSET, 0x28);
CHECK_LAYOUT(Vepu511ControlCfg, dvbm_cfg, VEPU511_CTL_OFFSET, 0x60);
CHECK_LAYOUT(Vepu511Status, st_enc, VEPU511_STATUS_OFFSET, 0x4020);
CHECK_LAYOUT(Vepu511ControlCfg, vs_ldly, VEPU511_CTL_OFFSET, 0x18);
CHECK_LAYOUT(Vepu511FrmCommon, enc_id, VEPU511_FRAME_OFFSET, 0x308);
CHECK_LAYOUT(Vepu511Dbg, dbg_dvbm_isp1, VEPU511_DBG_OFFSET, 0x516c);
CHECK_LAYOUT(Vepu511Dbg, dbg_dvbm_buf0_inf0, VEPU511_DBG_OFFSET, 0x5170);
CHECK_LAYOUT(Vepu511Dbg, dbg_dvbm_buf3_inf1, VEPU511_DBG_OFFSET, 0x518c);
CHECK_LAYOUT(Vepu511Dbg, dbg_dvbm_ctrl, VEPU511_DBG_OFFSET, 0x5190);
CHECK_LAYOUT(Vepu511Dbg, st_ppl_pos_vsp0, VEPU511_DBG_OFFSET, 0x5000);
CHECK_LAYOUT(Vepu511Dbg, st_ppl_pos_etpy, VEPU511_DBG_OFFSET, 0x5028);
#include <stdio.h>
#include <string.h>

static uint32_t word(const void *ptr)
{
    uint32_t value;
    memcpy(&value, ptr, sizeof(value));
    return value;
}

int main(void)
{
    Vepu511Status status = {0};
    status.st_enc.dvbm_fcnt_late = 1;
    if (word(&status.st_enc) != (1u << 20)) return 5;
    printf("ST_ENC 0x4020 dvbm_fcnt_late=%08x\n", word(&status.st_enc));
    Vepu511ControlCfg clear = {0};
    clear.enc_clr.dvbm_clr = 1;
    clear.int_clr.dvbm_err_clr = 1;
    if (word(&clear.enc_clr) != 4 || word(&clear.int_clr) != 0x8000) return 4;
    unsigned tested = 0;
    for (unsigned v = 0; v < 64; v++) {
        Vepu511ControlCfg c = {0};
        c.dvbm_cfg.dvbm_en = 1;
        c.dvbm_cfg.dvbm_isp_cnct = 1;
        c.dvbm_cfg.dvbm_vepu_cnct = 1;
        c.dvbm_cfg.src_badr_sel = (v >> 4) & 1;
        if (word(&c.dvbm_cfg) != (0x31 | ((v & 16) >> 3))) return 1;
        for (unsigned i = 0; i < 512; i++) {
            Vepu511FrmCommon pic = {0};
            pic.enc_id.vinf_req_en = pic.enc_id.vrsp_rtn_en = 1;
            pic.enc_id.frame_id = i & 255;
            pic.enc_id.source_id = i >> 8;
            pic.enc_id.frm_id_match = v & 1;
            pic.enc_id.src_id_match = (v >> 1) & 1;
            pic.enc_id.ch_id = (v >> 2) & 3;
            const unsigned expected = 0xc0000 | ((v & 12) << 14) | ((v & 2) << 12) |
                                      ((i & 256) << 4) | ((v & 1) << 8) | (i & 255);
            if (word(&pic.enc_id) != expected) return 2;
            tested++;
        }
    }
    Vepu511Dbg d = {0};
    d.dbg_dvbm_isp1.dbg_isp_work = 1;
    d.dbg_dvbm_isp1.dbg_isp_fcnt = 255;
    d.dbg_dvbm_isp1.dbg_isp_lcnt = 1440;
    d.dbg_dvbm_buf0_inf0.dbg_bf0_isp_fsid = 1;
    d.dbg_dvbm_buf0_inf0.dbg_bf0_isp_pnt = 1;
    d.dbg_dvbm_buf0_inf1.dbg_bf0_src_lcnt = 608;
    d.dbg_dvbm_buf0_inf1.dbg_bf0_vpu_lcnt = 768;
    d.dbg_dvbm_ctrl.dbg_vpu_fptr = 7;
    d.dbg_dvbm_ctrl.dbg_vpu_lrdy = 1;
    if (word(&d.dbg_dvbm_isp1) != (0x08ff0000 | 1440) ||
        word(&d.dbg_dvbm_buf0_inf0) != 0x41000000 ||
        word(&d.dbg_dvbm_buf0_inf1) != ((768 << 16) | 608) ||
        word(&d.dbg_dvbm_ctrl) != 0x2700) return 3;
    printf("%u VEPU511 field combinations and debug layout matched MPP\n", tested);
    return 0;
}
