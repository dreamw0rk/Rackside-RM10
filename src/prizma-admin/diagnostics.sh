# SPDX-License-Identifier: AGPL-3.0-or-later
# Explicit snapshot of numeric counters. No raw dmesg line leaves the RM10.
set -eu
export LC_ALL=C
if test -r /etc/prizma-daily-release && grep -qw prizma.daily /proc/cmdline; then :
elif test "$(uname -r)" = 6.12.69-rm10-slice1 && test -x /usr/libexec/rm10/os-slot; then :
else exit 40; fi
printf 'boot=%s\n' "$(cat /proc/sys/kernel/random/boot_id)"
dmesg 2>/dev/null | awk '
function timestamp(line,   parts,t) {
    sub(/^<[0-9]+>/,"",line)
    if(!match(line,/^\[[ ]*[0-9]+[.][0-9]+\]/))return -1
    t=substr(line,2,RLENGTH-2)
    if(split(t,parts,/[.]/)!=2 || parts[1]+0>9000000000)return -1
    return (parts[1]+0)*1000000+substr(parts[2] "000000",1,6)
}
NR==1 {first=timestamp($0)}
{lastline=$0}
function mark(key) { seen[key]=timestamp($0) }
function number(key,  n,v) {
    for(n=1;n<=NF;n++) {
        if(index($n,key "=")==1) {
            v=substr($n,length(key)+2)
            if(v ~ /^[0-9]+$/ && length(v)<=18) return v+0
        }
    }
    return -1
}
function interval(   a,b) {
    a=number("begin_ns"); b=number("end_ns")
    if(a<=0 || b<a || b-a>5000000000)return -1
    return int((b-a)/1000+0.5)
}
/MIPI_CSI2 ERR|MIPI drop frame|ERROR: size err/ {csi++; mark("csi")}
/vblank need/ {blank++; mark("vblank")}
/rkisp_stream_stop .*timeout/ {isp++; mark("isp_timeout")}
/prizma dvbm unarmed/ {admission++; mark("rejected")}
/mpp_task_timeout_work:.*processing time out!/ {timeout++; mark("mpp_timeout")}
/mpp_rkvenc2 .*resetting\.\.\./ {reset++; mark("reset")}
/LT6911C.* tx=(on|off|park) .* rc=-/ {txerr++; mark("tx_error")}
/LT6911C.* tx=on .* rc=0/ {starts++}
/LT6911C.* sample epoch=.* rc=-67/ {missing++}
/LT6911C observe irq=/ {
    epoch=number("irq"); edge=number("entry_ns"); debounce=number("delay_ms")
    live=(epoch>0 && edge>0 && debounce==100)
}
/LT6911C.*observe read=/ {
    if(live && number("read")==epoch) {
        diff=number("begin_ns")-edge
        if(diff>=0 && diff<=5000000000) sample=int(diff/1000+0.5)
        live=0
    }
}
/prizma observe isp begin_ns=/ {isp_wait=interval()}
/prizma observe cif begin_ns=/ {cif_wait=interval()}
END {
    if(!NR)exit 43
    last=timestamp(lastline)
    if(first>=0 && last>=first)printf "first_us=%.0f\nlast_us=%.0f\nlines=%d\n",first,last,NR
    printf "csi=%d\nvblank=%d\nisp_timeout=%d\nrejected=%d\nmpp_timeout=%d\nreset=%d\ntx_error=%d\n",csi,blank,isp,admission,timeout,reset,txerr
    printf "starts=%d\nno_signal_samples=%d\n",starts,missing
    for(k in seen)if(seen[k]>=0)printf "at_%s=%.0f\n",k,seen[k]
    if(sample>0)printf "irq_to_sample_us=%.0f\n",sample
    if(isp_wait>0)printf "isp_wait_us=%.0f\n",isp_wait
    if(cif_wait>0)printf "cif_wait_us=%.0f\n",cif_wait
}'
