// portal_html.h — the single setup page (served by portal.cpp). Credentials are posted as a
// multipart blob ("email\npassword", "ssid\npassword") so the firmware reads them through the upload
// callback into a fixed buffer, never into a String. The page itself says that the link is plain
// HTTP inside the WPA2 setup network.
#pragma once
#include <pgmspace.h>

static const char kPortalHtml[] PROGMEM = R"HTML(<!doctype html><html><head>
<meta name="viewport" content="width=device-width,initial-scale=1"><title>xbloom-screen setup</title>
<style>
body{background:#000;color:#fff;font:16px system-ui,sans-serif;margin:0;padding:20px;max-width:520px}
h1{font-size:20px;letter-spacing:2px}h2{font-size:13px;color:#a3a3a3;letter-spacing:2px;margin-top:28px}
input,textarea,select{width:100%;box-sizing:border-box;background:#161616;color:#fff;border:1px solid #2e2e2e;
border-radius:12px;padding:12px;margin:6px 0;font-size:16px}
button{background:#fff;color:#0c0c0c;border:0;border-radius:24px;padding:12px 22px;font-weight:700;margin-top:6px}
.note{color:#a3a3a3;font-size:13px}.ok{color:#5ddc8a}.err{color:#ff6b5e}
</style></head><body>
<h1>XBLOOM-SCREEN</h1>
<p id="apNote" class="note" hidden>Unofficial &mdash; not affiliated with xBloom. This page is plain HTTP inside the setup
Wi-Fi network (WPA2, one-time passphrase shown on the device). Your xBloom password is used once to log
in and is never stored; only the session token is kept on the device (unencrypted unless flash
encryption is enabled).</p>
<p id="staNote" class="note" hidden>Web Setup uses plain HTTP. Use a trusted local network.</p>
<div id="wifiBox" hidden><h2>1 &middot; WI-FI</h2>
<input id="ssid" placeholder="Network name (SSID)" autocomplete="off">
<input id="wpass" type="password" placeholder="Wi-Fi password">
<button onclick="sendBlob('/api/wifi',ssid.value+'\n'+wpass.value,'wifiMsg')">Save Wi-Fi</button>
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
<h2>STATUS</h2><div id="st" class="note">...</div>
<script>
var sess='';
function unlock(){fetch('/api/session',{method:'POST',headers:{'X-PIN':pinIn.value}}).then(r=>r.json())
.then(j=>{pinIn.value='';if(j.ok){sess=j.session;st()}show('pinMsg',j.ok,j.msg)}).catch(()=>show('pinMsg',0,'failed'))}
function show(id,ok,t){var e=document.getElementById(id);e.className=ok?'ok':'err';e.textContent=t}
function sendBlob(u,txt,id){var f=new FormData();f.append('b',new Blob([txt]),'b');
fetch(u,{method:'POST',body:f}).then(r=>r.json()).then(j=>show(id,j.ok,j.msg)).catch(()=>show(id,0,'failed'))}
function post(u,o,id,raw){fetch(u,{method:'POST',headers:{'Content-Type':'application/json','X-Session':sess},
body:raw!==undefined&&raw!==null?raw:JSON.stringify(o)}).then(r=>r.json()).then(j=>show(id,j.ok,j.msg)).catch(()=>show(id,0,'failed'))}
function st(){fetch('/api/state',{headers:sess?{'X-Session':sess}:{}}).then(r=>r.json()).then(j=>{
apNote.hidden=wifiBox.hidden=loginBox.hidden=!j.ap;staNote.hidden=j.ap;
pinBox.hidden=j.ap||!j.locked;recipeBox.hidden=j.locked;
document.getElementById('st').textContent=j.locked?'Enter the PIN shown on the device.':
'Wi-Fi: '+j.wifi+' · account: '+(j.loggedIn?j.email:'not logged in')+' · recipes: '+j.recipes+(j.msg?' · '+j.msg:'')
}).catch(()=>{recipeBox.hidden=true;document.getElementById('st').textContent='Setup unavailable. Check the device.'})}
st();setInterval(st,3000);
</script></body></html>)HTML";
