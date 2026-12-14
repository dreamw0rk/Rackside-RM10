// Deterministic display clock. No browser, credentials or screen contents needed.
import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
const source=readFileSync(new URL("../web/hybrid.js",import.meta.url));
const {framePresenter}=await import("data:text/javascript;base64,"+source.toString("base64"));

function setup(smooth) {
    let now=0, next=null, serial=0, dropped=0;
    const frames=[], shown=[], waits=[];
    const host={
        performance:{now:()=>now},
        requestAnimationFrame(callback) {
            assert.equal(next,null);
            next=callback;
            return ++serial;
        },
        cancelAnimationFrame(id) { assert.equal(id,serial); next=null; },
    };
    const panel={smooth, replaced(){ dropped++; }};
    const presenter=framePresenter((frame,sample)=>{
        shown.push(frame.id);
        waits.push(now-sample.decoded);
        frame.close();
    },panel,host);
    function push(t,mode=72) {
        now=t;
        const frame={id:frames.length, closed:false, close(){ assert.ok(!this.closed); this.closed=true; }};
        frames.push(frame);
        presenter.push(frame,{mode,decoded:now});
    }
    function tick(t) { now=t; const cb=next; next=null; cb?.(t); }
    function finish() {
        presenter.reset();
        assert.equal(next,null);
        assert.ok(frames.every(f=>f.closed));
        assert.equal(shown.length+dropped,frames.length);
    }
    return {shown,waits,push,tick,finish};
}

for (const [smooth,mode,expected] of [[true,72,[0,1]], [false,72,[1]], [true,78,[1]]]) {
    const p=setup(smooth);
    p.push(1,mode); p.push(12,mode); p.tick(16); p.tick(33);
    assert.deepEqual(p.shown,expected);
    p.finish();
}
{
    const p=setup(true);
    p.push(0); p.tick(1); // No waiting for a second frame
    p.push(2); p.push(3); p.push(4); p.tick(8); p.tick(20);
    p.push(22); p.push(50); p.tick(51); // Discard old frame after a stall
    p.push(60); p.push(68); p.finish(); p.tick(80);
    assert.deepEqual(p.shown,[0,2,3,5]);
}
console.log("Display pacing, bounded queue and frame release passed");

// Optional JSON array of anonymous arrival times in ms with a fixed duration.
if (process.argv[2]) {
    const trace=JSON.parse(readFileSync(process.argv[2]));
    for (const smooth of [false,true]) {
        let frames=0,wait=0;
        for (let phase=0;phase<48;phase++) {
            const p=setup(smooth);
            let t=trace.arrivals[0]+(phase/48)*1000/60;
            for (const a of trace.arrivals) {
                while(t<a) { p.tick(t); t+=1000/60; }
                p.push(a);
            }
            p.tick(t); p.tick(t+1000/60); p.finish();
            frames+=p.shown.length;
            wait+=p.waits.reduce((x,y)=>x+y,0);
        }
        console.log(JSON.stringify({smooth,fps:frames/48/trace.seconds,mean_wait_ms:wait/frames}));
    }
}
