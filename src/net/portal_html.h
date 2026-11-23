// portal_html.h — the single setup page (served by portal.cpp). Credentials are posted as a
// multipart blob ("email\npassword", "ssid\npassword") so the firmware reads them through the upload
// callback into a fixed buffer, never into a String. The page itself says that the link is plain
// HTTP inside the WPA2 setup network.
#pragma once
#include <pgmspace.h>

static const char kPortalHtml[] PROGMEM = R"HTML(<!doctype html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>xbloom-screen setup</title>
<style>
body{background:#000;color:#fff;font:16px system-ui,sans-serif;margin:0;padding:20px;max-width:520px}
h1{font-size:20px;letter-spacing:2px}h2{font-size:13px;color:#a3a3a3;letter-spacing:2px;margin-top:28px}
input,textarea,select{width:100%;box-sizing:border-box;background:#161616;color:#fff;border:1px solid #2e2e2e;
border-radius:12px;padding:12px;margin:6px 0;font-size:16px}
button{background:#fff;color:#0c0c0c;border:0;border-radius:24px;padding:12px 22px;font-weight:700;margin-top:6px}
.note{color:#a3a3a3;font-size:13px}.ok{color:#5ddc8a}.err{color:#ff6b5e}
.nets{border:1px solid #2e2e2e;border-radius:12px;overflow:hidden;margin:6px 0}
.net{box-sizing:border-box;display:flex;align-items:center;gap:10px;width:100%;margin:0;border-radius:0;background:#161616;color:#fff;
font-weight:400;text-align:left;padding:14px 12px;border-bottom:1px solid #2e2e2e}
.net:last-child{border-bottom:0}.net.sel{background:#fff;color:#0c0c0c}.net .n{flex:1;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.bars{display:inline-flex;align-items:flex-end;gap:2px;height:14px}.bars i{width:4px;background:#555;border-radius:1px}
.bars i.on{background:currentColor}.lk{width:16px;text-align:center;font-size:13px}
.ghost{background:transparent;color:#fff;border:1px solid #2e2e2e;padding:8px 16px;font-weight:400}
</style></head><body>
<h1>XBLOOM-SCREEN</h1>
<p id="apNote" class="note" hidden>Unofficial &mdash; not affiliated with xBloom. This page is plain HTTP inside the setup
Wi-Fi network (WPA2, passphrase shown on the device). Your xBloom password is used once to log
in and is never stored; only the session token is kept on the device (unencrypted unless flash
encryption is enabled).</p>
<p id="staNote" class="note" hidden>Web Setup uses plain HTTP. Use a trusted local network.</p>
<div id="wifiBox" hidden><h2>1 &middot; WI-FI</h2>
<div id="wSaved" hidden><div class="net" style="border:1px solid #2e2e2e;border-radius:12px"><span class="n" id="wSavedTxt"></span></div>
<button class="ghost" onclick="changeWifi()">Change</button></div>
<div id="wForm">
<div id="nets" class="nets"></div>
<button class="ghost" onclick="scan(1)">Rescan</button> <span id="scanMsg" class="note"></span>
<input id="ssid" placeholder="Network name (SSID)" autocomplete="off" hidden>
<input id="wpass" type="password" placeholder="Wi-Fi password">
<button onclick="saveWifi()">Save Wi-Fi</button></div>
<div id="wifiMsg" class="note"></div></div>
<div id="loginBox" hidden><h2>2 &middot; XBLOOM ACCOUNT</h2>
<input id="email" type="email" placeholder="Email" autocomplete="username">
<input id="pass" type="password" placeholder="Password" autocomplete="current-password">
<button onclick="sendBlob('/api/login',email.value+'\n'+pass.value,'loginMsg');pass.value=''">Log in</button>
<div id="loginMsg" class="note"></div></div>
<div id="pinBox" hidden><h2>PIN</h2>
<input id="pinIn" inputmode="numeric" maxlength="6" placeholder="6-digit PIN shown on the device" autocomplete="off">
<button onclick="unlock()">Unlock</button><div id="pinMsg" class="note"></div></div>
<div id="recipeBox" hidden><h2>SHARE LINK</h2>
<input id="share" placeholder="https://share-h5.xbloom.com/?id=...">
<button onclick="post('/api/import',{share:share.value},'shareMsg')">Import</button>
<div id="shareMsg" class="note"></div>
<h2>RECIPE JSON</h2>
<textarea id="rj" rows="6" placeholder='{"name":"My recipe","dose_g":16,"grind":62,"rpm":100,"cup":"omni","pours":[{"ml":45,"temp_c":93,"pattern":"spiral","agitate":"after","pause_s":40,"flow":3.0}]}'></textarea>
<button onclick="post('/api/recipe',null,'rjMsg',rj.value)">Add recipe</button>
<div id="rjMsg" class="note"></div></div>
<p id="wNote" class="note">The device remembers your Wi-Fi and its password; you only enter it once.</p>
<h2>STATUS</h2><div id="st" class="note">...</div>
<script>
var sess='',pick=null,scanned=0,scanT=0;
function bars(n){var b=document.createElement('span');b.className='bars';for(var i=0;i<4;i++){var x=document.createElement('i');
x.style.height=(4+i*3.4)+'px';if(i<n)x.className='on';b.appendChild(x)}return b}
function row(label,b,lock,cb,sel){var r=document.createElement('button');r.type='button';r.className='net'+(sel?' sel':'');
var t=document.createElement('span');t.className='n';t.textContent=label;r.appendChild(t);
var l=document.createElement('span');l.className='lk';l.textContent=lock?'\u{1F512}':'';r.appendChild(l);
if(b!==null)r.appendChild(bars(b));r.onclick=cb;return r}
var lastNets=[],wChange=0;
// Saved network: the device keeps it (and its password) across reboots; only "Change" shows the form.
function wifiView(j){var saved=!!j.ssid&&!wChange;wSaved.hidden=!saved;wForm.hidden=saved;
if(saved)wSavedTxt.textContent='Saved: '+j.ssid+' ('+j.wifi+')'}
function changeWifi(){wChange=1;wSaved.hidden=true;wForm.hidden=false}
function choose(p){pick=p;var other=p==='other';ssid.hidden=!other;
wpass.hidden=!!(p&&!other&&!p.secured);if(wpass.hidden)wpass.value='';if(other)ssid.focus();else if(!wpass.hidden)wpass.focus();render()}
function render(){var box=document.getElementById('nets');box.textContent='';
lastNets.forEach(function(n){box.appendChild(row(n.ssid,n.bars,n.secured,function(){choose(n)},pick&&pick!=='other'&&pick.ssid===n.ssid))});
box.appendChild(row('Other network\u2026',null,false,function(){choose('other')},pick==='other'))}
// The device scans once before the setup network starts; this only reads that list (a scan while
// the phone is connected would disconnect it). Rescan is refused by the device while connected.
function scan(f,tries){clearTimeout(scanT);tries=tries||0;scanMsg.className='note';scanMsg.textContent='Loading\u2026';
fetch('/api/scan'+(f?'?rescan=1':'')).then(r=>r.json()).then(j=>{
if(j.nets.length||!j.scanning){lastNets=j.nets;if(pick&&pick!=='other'&&!lastNets.some(n=>n.ssid===pick.ssid))pick=null;render()}
if(j.scanning&&tries<8){scanT=setTimeout(function(){scan(0,tries+1)},1500);return}
if(j.msg)show('scanMsg',j.ok,j.msg);else scanMsg.textContent=j.nets.length?j.nets.length+' networks':'No networks found';
if(!j.nets.length&&!pick)choose('other')}).catch(()=>{if(tries<3)scanT=setTimeout(function(){scan(0,tries+1)},3000);
else{show('scanMsg',0,'List unavailable - use Other network');if(!pick)choose('other')}})}
function saveWifi(){var s=(!pick||pick==='other')?ssid.value:pick.ssid;
if(!s){show('wifiMsg',0,'Pick a network');return}wChange=0;
sendBlob('/api/wifi',s+'\n'+(wpass.hidden?'':wpass.value),'wifiMsg')}
function unlock(){fetch('/api/session',{method:'POST',headers:{'X-PIN':pinIn.value}}).then(r=>r.json())
.then(j=>{pinIn.value='';if(j.ok){sess=j.session;st()}show('pinMsg',j.ok,j.msg)}).catch(()=>show('pinMsg',0,'failed'))}
function show(id,ok,t){var e=document.getElementById(id);e.className=ok?'ok':'err';e.textContent=t}
function sendBlob(u,txt,id){var f=new FormData();f.append('b',new Blob([txt]),'b');show(id,1,'Sending\u2026');
fetch(u,{method:'POST',body:f}).then(r=>r.json()).then(j=>show(id,j.ok,j.msg))
.catch(()=>show(id,0,'No reply - your phone may have reconnected. Watch STATUS below before retrying.'))}
function post(u,o,id,raw){fetch(u,{method:'POST',headers:{'Content-Type':'application/json','X-Session':sess},
body:raw!==undefined&&raw!==null?raw:JSON.stringify(o)}).then(r=>r.json()).then(j=>show(id,j.ok,j.msg)).catch(()=>show(id,0,'failed'))}
// Status poll: tolerant of the phone briefly leaving the network (Wi-Fi connect, login).
var stBusy=0,stFails=0,seenAp=0,doneOnce=0;
function st(){if(stBusy)return;stBusy=1;var ac=new AbortController(),to=setTimeout(function(){ac.abort()},6000);
fetch('/api/state',{headers:sess?{'X-Session':sess}:{},signal:ac.signal}).then(r=>r.json()).then(j=>{
stBusy=0;clearTimeout(to);stFails=0;if(j.ap)seenAp=1;
apNote.hidden=wifiBox.hidden=loginBox.hidden=!j.ap;staNote.hidden=j.ap;if(j.ap&&!scanned){scanned=1;render();scan(0)}
pinBox.hidden=j.ap||!j.locked;recipeBox.hidden=j.locked;if(j.ap)wifiView(j);
var m=j.msg||'';
if(j.ap&&m.indexOf('Login')===0)show('loginMsg',0,m);
else if(j.ap&&j.loggedIn){doneOnce=1;show('loginMsg',1,'Logged in as '+j.email+(m?' \u00b7 '+m:''))}
if(j.ap&&m.indexOf('Wi-Fi')===0)show('wifiMsg',m.indexOf('failed')<0,m);
document.getElementById('st').textContent=j.locked?'Enter the PIN shown on the device.':
'Wi-Fi: '+j.wifi+' \u00b7 account: '+(j.loggedIn?j.email:'not logged in')+' \u00b7 recipes: '+j.recipes+(m?' \u00b7 '+m:'')
}).catch(()=>{stBusy=0;clearTimeout(to);stFails++;var e=document.getElementById('st');
if(doneOnce)e.textContent='Setup finished - the setup network has closed. You can rejoin your home Wi-Fi.';
else if(seenAp&&stFails<40)e.textContent='Working\u2026 (your phone may reconnect to the setup network)';
else{recipeBox.hidden=true;e.textContent='Setup unavailable. Check the device.'}})}
st();setInterval(st,3000);
</script></body></html>)HTML";
