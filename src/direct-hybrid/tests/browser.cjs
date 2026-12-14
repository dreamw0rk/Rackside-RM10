// Offline browser integration: upstream markup and modules, real video, simulated WS transport.
// Run with playwright installed and a test build, KVMD_SRC, HYBRID_BUILD, REPLAY_FILE.
const {chromium} = require("playwright");
const fs = require("node:fs"), path = require("node:path"), assert = require("node:assert/strict");
const web = path.resolve(process.env.KVMD_SRC,"web");
const installed = path.resolve(process.env.HYBRID_BUILD,"web");
const frames = fs.readFileSync(process.env.REPLAY_FILE), packets = [];
for (let pos=0;pos<frames.length;) {
    const i=frames.readUInt32LE(pos), n=frames.readUInt32LE(pos+4);
    pos+=12;
    if (n) packets.push([i,frames.subarray(pos,pos+n)]);
    pos+=n;
}
assert.equal(packets[0][1][2],78);
const width=packets[0][1].readUInt16LE(9), height=packets[0][1].readUInt16LE(11);
assert.ok((width===1920 && height===1080) || (width===2560 && height===1440));
const hello = JSON.stringify({event_type:"media",event:{video:{
    h264:{profile_level_id:"42E01F"},hybrid:{version:2,timing:2,tile:32,hevc:"hev1.1.6.L153.B0"}
}}});
const sleep = ms=>new Promise(r=>setTimeout(r,ms));
async function test(browser, fallback) {
    const page = await browser.newPage({viewport:{width:1360,height:900}});
    const errors=[], started=[];
    page.on("pageerror", e=>errors.push(e.message));
    const get = name=>page.locator("#"+name);
    await page.route("**/*", route=>{
        const url = new URL(route.request().url());
        if (url.origin!=="https://localhost") return route.abort();
        if (url.pathname==="/kvm/") {
            const body=fs.readFileSync(path.join(web,"kvm/index.html"),"utf8")
                .replace(/<script\b[^>]*>[\s\S]*?<\/script>/gi,"");
            return route.fulfill({body,contentType:"text/html"});
        }
        let file=path.join(web,url.pathname);
        if (url.pathname.startsWith("/share/js/kvm/") && ["stream.js","stream_media.js","hybrid.js","hybrid.wasm"].includes(path.basename(file)))
            file=path.join(installed,path.basename(file));
        if (!fs.existsSync(file) || !fs.statSync(file).isFile()) return route.fulfill({status:404,body:""});
        return route.fulfill({path:file});
    });
    let socket, requests=0;
    await page.routeWebSocket("wss://localhost/api/media/ws",ws=>{
        ws.onMessage(msg=>{
            if (typeof msg==="string") {
                const reply = JSON.parse(msg).event;
                if(reply.format==="hybrid") assert.equal(reply.timing,2);
                started.push(reply.format);
                socket=ws;
            } else if (msg[0]===0) ws.send(Buffer.from([255]));
            else if (msg[0]===1) requests++;
        });
        ws.send(hello);
    });
    await page.goto("https://localhost/kvm/");
    await page.evaluate(async ({unsupported,width,height})=>{
        if(unsupported) VideoDecoder.isConfigSupported=async()=>({supported:false});
        const {setRootPrefix}=await import("/share/js/vars.js");
        setRootPrefix("../");
        const {Streamer}=await import("/share/js/kvm/stream.js");
        const {tools}=await import("/share/js/tools.js");
        const win=document.getElementById("stream-window");
        const manager=await import("/share/js/wm.js");
        manager.initWindowManager();
        manager.wm.showWindow(win);
        tools.storage.set("stream.mode","hybrid");
        const stream = new Streamer();
        await new Promise(resolve=>stream.ensureDeps(resolve));
        const range={min:1,max:60};
        stream.setState({features:{h264:true},limits:{desired_fps:range,h264_bitrate:{min:25,max:20000},h264_gop:range},
                         streamer:{source:{online:true,resolution:{width,height}}}});
    },{unsupported:fallback,width,height});
    for (let i=0; i<100 && !started.length; i++) await sleep(50);
    assert.equal(started[0],fallback?"h264":"hybrid",errors.join(", "));
    const checked = () =>page.locator('input[name="stream-mode-radio"]:checked').inputValue();
    if(!fallback) {
        assert.equal(await checked(),"hybrid");
        assert.equal(await page.evaluate(()=>localStorage.getItem("stream.mode")), "media");
        assert.equal(await page.evaluate(()=>localStorage.getItem("stream.direct.hybrid")), "1");
        const info = ()=>get("stream-info").textContent();
        const checkMode=async name=>{
            await page.waitForFunction(s=>document.getElementById("stream-info").innerText.includes(s),name,{timeout:3500});
            assert.ok((await info()).includes(width+"x"+height));
        };
        const pacing=get("hybrid-pacing");
        assert.equal(await pacing.inputValue(),"smooth");
        await pacing.evaluate(el=>{el.value="latest";el.onchange();});
        assert.equal(await page.evaluate(()=>localStorage.getItem("hybrid.pacing")),"latest");
        await pacing.evaluate(el=>{el.value="smooth";el.onchange();});
        const cursor=get("hybrid-pointer");
        assert.equal(await cursor.inputValue(),"crosshair");
        await get("stream-box").evaluate(el=>el.classList.add("stream-box-mouse-dot"));
        await cursor.evaluate(el=>{el.value="default";el.onchange();});
        assert.equal(await get("stream-box").evaluate(el=>el.style.cursor),"default");
        await get("hybrid-stats").evaluate(el=>el.click());
        assert.equal(await get("hybrid-hud").isVisible(),true);
        let last;
        for (const [,msg] of packets) {
            if (last && last!==msg[2]) await checkMode(last===78?"NV12 lossless":"H.265");
            const head=Buffer.alloc(11);
            head[0]=2;head[1]=msg[1];head[2]=msg[2]===72?1:0;
            head.writeUInt16LE(8700,7);
            socket.send(Buffer.concat([head,msg.subarray(2)]));
            last=msg[2];
            await sleep(last===72 ? 26 : 12);
        }
        await checkMode("NV12 lossless");
        assert.equal(await get("stream-canvas").evaluate((c,[w,h])=>c.width===w && c.height===h,[width,height]),true);
        assert.equal(await checked(),"hybrid");
        assert.match(await get("hybrid-hud").textContent(),/Encode +8.7 ms/);
        // A damaged delta must never paint. One key request recovers the same session.
        assert.equal(requests,0);
        const damaged = Buffer.from(packets.find(([,m])=>m[2]===78 && !m[1])[1]);
        damaged[damaged.length-1]^=1;
        socket.send(damaged);
        for (let i=0; i<80 && !requests; i++) await sleep(25);
        assert.equal(requests,1);
        socket.send(packets[0][1]);
        await sleep(2800);
        assert.equal(await checked(),"hybrid");
        await get("stream-mode-radio-media").evaluate(el=>el.click());
    }
    assert.equal(await checked(),"media");
    assert.equal(await get("hybrid-hud").count(),0);
    assert.equal(await get("hybrid-controls").count(),0);
    assert.equal(await page.evaluate(()=>localStorage.getItem("stream.direct.hybrid")), "0");
    assert.deepEqual(errors,[]);
    console.log(fallback?"HEVC fallback passed":"Hybrid UI and both transitions passed",started);
    await page.close();
}

(async()=>{
    const browser=await chromium.launch({channel:"chrome",headless:true,args:["--disable-background-networking"]});
    try { await test(browser,false); await test(browser,true); }
    finally { await browser.close(); }
})().catch(e=>{console.error(e.stack.slice(0,730)); process.exitCode=1;});
