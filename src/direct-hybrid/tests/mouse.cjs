// No connection to a KVM. Drive the real input handlers with a synthetic
// 1 kHz pointer source and measure emissions into an in-memory socket.
const {chromium} = require("playwright");
const fs = require("node:fs"), path = require("node:path"), assert = require("node:assert/strict");
const root = path.resolve(process.env.KVMD_SRC,"web");
const installed = path.resolve(process.env.HYBRID_BUILD,"web/mouse.js");

async function measure(browser, stock) {
    const page = await browser.newPage();
    const errors = [];
    page.on("pageerror",e=>errors.push(e.message));
    await page.route("**/*", route=>{
        const url = new URL(route.request().url());
        if (url.origin !== "https://localhost") return route.abort();
        if (url.pathname==="/kvm/") {
            const body=fs.readFileSync(path.join(root,"kvm/index.html"),"utf8")
                .replace(/<script\b[^>]*>[\s\S]*?<\/script>/gi,"");
            return route.fulfill({body,contentType:"text/html"});
        }
        const file=(!stock && url.pathname==="/share/js/kvm/mouse.js") ? installed : path.join(root,url.pathname);
        if(!fs.existsSync(file) || !fs.statSync(file).isFile()) return route.fulfill({status:404,body:""});
        return route.fulfill({path:file});
    });
    await page.goto("https://localhost/kvm/");
    const result = await page.evaluate(async stock=>{
        const {Mouse}=await import("/share/js/kvm/mouse.js");
        const {tools}=await import("/share/js/tools.js");
        const get=id=>document.getElementById(id);
        const slider=get("hid-mouse-rate-slider");
        const box=get("stream-box");
        const data=[];
        const mouse=new Mouse(()=>({x:0,y:0,width:1920,height:1080}),()=>{});
        const socket={sendHidEvent:e=>data.push({e,t:performance.now()})};
        mouse.setSocket(socket);
        mouse.setState(true,true,true,false);
        const send=(x,raw)=>box.dispatchEvent(raw ?
            new PointerEvent("pointerrawupdate",{clientX:x,clientY:32,pointerType:"mouse"}) :
            new MouseEvent("mousemove",{clientX:x,clientY:32}));
        const sleep=ms=>new Promise(resolve=>setTimeout(resolve,ms));
        function check(value) {if(!value)throw Error("Mouse event invariant failed");}
        const interval=slider.valueAsNumber;
        check(interval===(stock?10:4));
        if(!stock) check(slider.min==="1" && slider.step==="1");
        const t0=performance.now();
        let index=0, last=0;
        await new Promise(resolve=>{
            const {port1,port2}=new MessageChannel();
            port1.onmessage=()=>{
                let elapsed=performance.now()-t0;
                if(elapsed>=1000) {port1.close();port2.close();resolve();return;}
                if(index<=elapsed) {
                    last=index;
                    send(index,true);
                    send(index,false);
                    index=Math.floor(elapsed)+1;
                }
                port2.postMessage(1);
            };
            port2.postMessage(1);
        });
        await sleep(50);
        const count=data.length;
        const perSecond=1000*(count-1)/(data[count-1].t-data[0].t);
        check(data.at(-1).e.event.to.x===tools.remap(last,0,1919,-32768,32767));
        if(!stock){
            check(data.length<300);
            data.length=0;
            // No raw events in the fallback path. Flush the latest position before click.
            slider.value=70;
            slider.dispatchEvent(new Event("input"));
            send(100,false);send(232,false);send(340,false);
            box.dispatchEvent(new MouseEvent("mousedown",{button:0}));
            box.dispatchEvent(new MouseEvent("mouseup",{button:0}));
            await sleep(90);
            check(data.at(-3).e.event_type==="mouse_move");
            check(data.at(-3).e.event.to.x===tools.remap(340,0,1919,-32768,32767));
            check(data.at(-2).e.event.state && !data.at(-1).e.event.state);
            data.length=0;
            send(1,false);send(12,false);
            mouse.setSocket(null);mouse.setSocket(socket);
            await sleep(95);
            check(data.length===1);
            slider.value=1;
            slider.dispatchEvent(new Event("input"));
            check(localStorage.getItem("hid.mouse.direct_rate")==="1");
            check(get("hid-mouse-rate-value").innerText==="1 ms");
        }
        return {interval,updates:count,updatesPerSecond:Math.round(perSecond)};
    },stock);
    assert.deepEqual(errors,[]);
    await page.close();
    return result;
}
(async()=>{
    const browser=await chromium.launch({channel:"chrome",headless:true,args:["--disable-background-networking"]});
    try {
        const stock=await measure(browser,true), fast=await measure(browser,false);
        console.log(JSON.stringify({stock,fast}));
        assert.ok(fast.updatesPerSecond>stock.updatesPerSecond*1.5);
    } finally {await browser.close();}
})().catch(e=>{console.error(e.stack.slice(0,550));process.exitCode=1;});
