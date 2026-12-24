// US waters map for Track Viewer: draws official NOAA chart data (ENC Direct to GIS) in a clean style.
// The data is fetched in squares for the area on screen only. Not for navigation.
const NoaaChart=(()=>{
  const URL0='https://encdirect.noaa.gov/arcgis/rest/services/encdirect/enc_', U=2**25, KEEP=260, OLD=30*864e5, STORE='track-viewer-noaa';
  const A={da:'DRVAL1,DRVAL2',dr:'DRVAL1',land:'DSNM',coast:'DSNM',con:'VALDCO',bcn:'OBJNAM,CATLAM',buoy:'OBJNAM,CATLAM',light:'LITCHR,COLOUR,SIGPER',br:'OBJNAM,CATBRG,VERCLR,VERCCL',brl:'OBJNAM,CATBRG,VERCLR,VERCCL',anc:'DSNM',rtr:'OBJNAM',rtr2:'OBJNAM',snd:'Z',sna:'OBJNAM',lna:'OBJNAM',tp:'OBJNAM',ta:'OBJNAM'};
  // one square of each set: size in degrees, how much the lines may be simplified, and NOAA's layer numbers, most important first
  const H={da:227,land:233,coast:84,con:104};
  const SETS={
    g:{svc:'general',deg:4,off:.003,L:{da:117,land:121,coast:58}},
    c:{svc:'coastal',deg:1,off:.0004,L:{da:166,land:171,coast:70,rtr:['harbour',134],rtr2:['approach',139],tp:20,ta:109}},
    a:{svc:'approach',deg:.25,off:.00008,L:{da:232,land:238,coast:88,con:108,tp:23,ta:147}},
    b:{svc:'harbour',deg:.25,off:.00008,L:{...H,tp:21,ta:142}}, // where the approach charts have nothing
    m:{svc:'harbour',deg:.25,off:.00005,L:{dr:228,bcn:1,buoy:6,rtr:134,br:141,brl:87}},
    h:{svc:'harbour',deg:.125,off:.000015,L:{...H,dr:228,bcn:1,buoy:6,rtr:134,br:141,brl:87,light:11,snd:76,anc:186,sna:237,lna:234}}};
  const C={land:'#f3efe4',none:'#e6e9ea',line:'#a39c88',route:'#b5179e'}, FONT='-apple-system,Segoe UI,sans-serif';
  const TINT=[[0,'#cfd9c4'],[6,'#a5cae6'],[12,'#c8dff0'],[18,'#e1eef7'],[30,'#eef6fb'],[1e9,'#f8fbfd']]; // depth in feet, less than
  const WIDE=TINT.length, NONE=WIDE+1; TINT.push([1/0,'#c6d1d9'],[1/0,C.none]); // only a wide range given (such as 0-18 or 0-60 ft), and no depth given at all
  const X=l=>(l+180)/360, Y=l=>{ const p=l*Math.PI/180; return (1-Math.log(Math.tan(p)+1/Math.cos(p))/Math.PI)/2; };
  const ft=m=>Math.round(m*3.28084), tintOf=m=>{ const d=m<0?-1:ft(m); return TINT.findIndex(t=>d<t[0]); };
  const cells=new Map(), views=new Map(); let busy=0, want=[], ver=0, fails=0, failAt=0, onChange=()=>{}, legendBox=[0,0];
  const levelOf=s=>{ const z=Math.log2(s/256); return z<7?-1:z<9.5?0:z<12?1:z<13.9?2:z<15.3?3:4; };
  const plan=l=>l<0?[]:l===0?['g']:l===1?['g','c']:l===2?['c','a','m']:['a','h'];

  function cell(set,i,j){ const k=set+'/'+i+'/'+j; let c=cells.get(k); if(c){ cells.delete(k); cells.set(k,c); return c; }
    const d=SETS[set].deg; c={k,set,w:i*d,s:j*d,ox:X(i*d),oy:Y((j+1)*d),d:{},n:{},bad:{},used:0}; cells.set(k,c);
    if(cells.size>KEEP) for(const [q,o] of cells){ if(cells.size<=KEEP) break; if(Date.now()-o.used>5000) cells.delete(q); } return c; }
  function inView(set,V,W,H){ const s=V.scale, d=SETS[set].deg, lon=x=>x*360-180, lat=y=>Math.atan(Math.sinh(Math.PI*(1-2*y)))*180/Math.PI, r=[];
    const i0=Math.floor(lon(Math.max(0,V.ox/s))/d), i1=Math.floor(lon(Math.min(1,(V.ox+W)/s))/d), j0=Math.floor(lat(Math.min(1,(V.oy+H)/s))/d), j1=Math.floor(lat(Math.max(0,V.oy/s))/d);
    if((i1-i0+1)*(j1-j0+1)>40) return r;
    for(let j=j0;j<=j1;j++) for(let i=i0;i<=i1;i++){ if((i+1)*d<=-180||i*d>-64||(j+1)*d<=17||j*d>72) continue; const c=cell(set,i,j); c.used=Date.now(); r.push(c); } return r; }
  const empty=c=>c.d.da&&!c.n.da;

  // ---- loading: at most 6 at a time, only what is on screen, main things first; kept on this device for 30 days
  async function get(url){ let st=null; try{ st=await caches.open(STORE); const r=await st.match(url); if(r&&Date.now()-r.headers.get('x-t')<OLD) return await r.json(); }catch(e){ st=null; }
    const ac=new AbortController(), to=setTimeout(()=>ac.abort(),30000);
    try{ const r=await fetch(url,{signal:ac.signal,referrerPolicy:'strict-origin'}); if(!r.ok) throw new Error('HTTP '+r.status); const t=await r.text(), j=JSON.parse(t); if(!j.features) throw new Error('no data');
      if(st) st.put(url,new Response(t,{headers:{'x-t':String(Date.now())}})).catch(()=>{}); return j; } finally { clearTimeout(to); } }
  async function trim(){ try{ const st=await caches.open(STORE), k=await st.keys(); if(k.length>900) for(const q of k.slice(0,k.length-600)) await st.delete(q); }catch(e){} }
  async function load(c,name){ const S=SETS[c.set], id=S.L[name], svc=Array.isArray(id)?id[0]:S.svc, no=Array.isArray(id)?id[1]:id, f=[];
    const q=`${URL0}${svc}/MapServer/${no}/query?geometry=${c.w},${c.s},${c.w+S.deg},${c.s+S.deg}&geometryType=esriGeometryEnvelope&inSR=4326&outSR=4326&where=1%3D1&outFields=${A[name]}&geometryPrecision=5&maxAllowableOffset=${/na$|^ta$/.test(name)?.001:S.off}&f=geojson`;
    for(let p=0;p<4;p++){ const j=await get(p?q+'&resultOffset='+f.length:q); f.push(...j.features.filter(x=>x.geometry)); if(!(j.exceededTransferLimit||(j.properties&&j.properties.exceededTransferLimit))||!j.features.length) break; }
    c.n[name]=f.length; c.d[name]=parse(c,name,f); }
  function pump(){ while(busy<6&&want.length){ const [c,name]=want.shift(); if(c.d[name]||c.bad[name]===1) continue; c.bad[name]=1; busy++;
      load(c,name).then(()=>{ c.bad[name]=0; fails=0; ver++; },()=>{ c.bad[name]=Date.now(); fails++; failAt=Date.now(); setTimeout(()=>onChange(),15500); }).finally(()=>{ busy--; pump(); if(!busy) ver++; onChange(); }); } }
  function parts(g){ const c=g.coordinates; return g.type==='Point'?[[c]]:g.type==='LineString'||g.type==='MultiPoint'?[c]:g.type==='Polygon'||g.type==='MultiLineString'?c:g.type==='MultiPolygon'?c.flat():[]; }
  function parse(c,name,fs){ // coordinates become paths, counted from the corner of the square so that they stay exact
    const add=(P,g,close)=>{ for(const r of parts(g)){ r.forEach((p,i)=>{ const x=(X(p[0])-c.ox)*U, y=(Y(p[1])-c.oy)*U; i?P.lineTo(x,y):P.moveTo(x,y); }); if(close) P.closePath(); } };
    const mid=g=>{ let a=1e9,b=1e9,e=-1e9,f=-1e9; for(const r of parts(g)) for(const p of r){ const x=X(p[0]),y=Y(p[1]); if(x<a)a=x;if(x>e)e=x;if(y<b)b=y;if(y>f)f=y; } return [(a+e)/2,(b+f)/2]; };
    const one=new Path2D();
    switch(name){
      case 'da': { const o={}; for(const f of fs){ const v=f.properties.DRVAL1, t=v==null?NONE:v>=0&&v<3.6&&f.properties.DRVAL2-v>3.7?WIDE:tintOf(v); add(o[t]||(o[t]=new Path2D()),f.geometry,1); } return o; }
      case 'dr': return fs.map(f=>{ const p=new Path2D(); add(p,f.geometry,1); return {p,t:f.properties.DRVAL1==null?3:tintOf(f.properties.DRVAL1)}; });
      case 'land': for(const f of fs) add(one,f.geometry,1); return one;
      case 'coast': case 'rtr': case 'rtr2': for(const f of fs) add(one,f.geometry,0); return one;
      case 'anc': for(const f of fs) add(one,f.geometry,1); return {p:one,m:fs.map(f=>mid(f.geometry))};
      case 'con': { const l=[]; for(const f of fs){ add(one,f.geometry,0); const v=ft(f.properties.VALDCO||0); if(v>0) for(const r of parts(f.geometry)) if(r.length>7){ const p=r[r.length>>1]; l.push([X(p[0]),Y(p[1]),v]); } } return {p:one,l}; }
      case 'br': case 'brl': return fs.map(f=>{ const p=new Path2D(), q=f.properties, m=mid(f.geometry); add(p,f.geometry,name==='br'); const open=/bascule|swing|lift|opening|draw/i.test(q.CATBRG||''); return {p,m,poly:name==='br',open,h:Math.floor(((open?q.VERCCL||q.VERCLR:q.VERCLR||q.VERCCL)||0)*3.28084+1e-6),name:(q.OBJNAM||'').replace(/\/.*/,'')}; });
      case 'snd': return fs.map(f=>{ const p=f.geometry.coordinates, v=f.properties.Z??p[2]; return v==null?null:[X(p[0]),Y(p[1]),ft(v)]; }).filter(Boolean);
      case 'bcn': case 'buoy': return fs.map(f=>{ const p=f.geometry.coordinates, n=(f.properties.OBJNAM||'').match(/(\d+[A-Z]*)$/); return {x:X(p[0]),y:Y(p[1]),lam:+f.properties.CATLAM,t:n?n[1]:'',buoy:name==='buoy',priv:/Marina|Private|Club/i.test(f.properties.OBJNAM||'')}; });
      case 'light': return fs.map(f=>{ const p=f.geometry.coordinates, q=f.properties, k=String(q.COLOUR||'').split(',')[0], c1={1:'F',2:'Fl',3:'LFl',4:'Q',7:'Iso',8:'Oc'}[q.LITCHR], c2={1:'W',3:'R',4:'G'}[k]; return {x:X(p[0]),y:Y(p[1]),col:{3:'#d62839',4:'#0f9d4a'}[k]||'#c79a00',t:c1&&c2?`${c1} ${c2}${q.SIGPER&&c1!=='Q'?' '+q.SIGPER+'s':''}`:''}; });
      default: return fs.filter(f=>f.properties.OBJNAM).map(f=>[...mid(f.geometry),f.properties.OBJNAM.replace(/^Saint /,'St. ').replace(/ Saint /,' St. ')]); } }

  // ---- drawing. Two pictures: water and land go under the tracks, marks and numbers on top
  function build(V,W,H,k){ const lv=levelOf(V.scale), sets=plan(lv).map(s=>inView(s,V,W,H)), all=[];
    for(let i=0;i<sets.length;i++) for(const c of sets[i]) if(lv===2&&c.set==='a'||c.set==='a'&&empty(c)){ /* the approach charts have gaps where a harbor chart exists */  const b=cell('b',Math.round(c.w/.25),Math.round(c.s/.25)); b.used=Date.now(); if(!sets.b) sets.b=[]; sets.b.push(b); }
    const order=sets.b?sets.flatMap((s,i)=>s.length&&s[0].set==='a'?[s,sets.b]:[s]):sets, top=order[order.length-1]||[];
    want=[]; const now=Date.now(), rest=[]; // finest squares first, and the shapes before the details
    for(const s of order.slice().reverse()) for(const c of s) Object.keys(SETS[c.set].L).forEach((n,i)=>{ if(s!==top&&c.set!=='b'&&!(lv===2&&c.set==='a')&&!(lv===2&&c.set==='c'&&i<3)&&i>2) return; if(!c.d[n]&&(!c.bad[n]||(c.bad[n]>1&&now-c.bad[n]>15000))) rest.push([i+(s===top||c.set==='b'||c.set==='a'&&lv===2?0:20),c,n]); });
    rest.sort((p,q)=>p[0]-q[0]); want=rest.map(r=>[r[1],r[2]]); pump();
    const mk=()=>{ const c=document.createElement('canvas'); c.width=Math.max(1,Math.round(W*k)); c.height=Math.max(1,Math.round(H*k)); return c; }, under=mk(), over=mk(), u=under.getContext('2d'), o=over.getContext('2d');
    const s=V.scale, f=s/U, at=(x,c)=>x.setTransform(k*f,0,0,k*f,k*(c.ox*s-V.ox),k*(c.oy*s-V.oy)), flat=x=>x.setTransform(k,0,0,k,0,0);
    for(const L of order){
      if(L===order[0]) for(const c of L) if(c.n.da){ const d=SETS[c.set].deg; at(u,c); u.fillStyle=C.none; u.fillRect(0,0,(X(c.w+d)-c.ox)*U,(Y(c.s)-c.oy)*U); }
      for(let t=TINT.length-1;t>=0;t--) for(const c of L) if(c.d.da&&c.d.da[t]){ at(u,c); u.fillStyle=TINT[t][1]; u.fill(c.d.da[t]); }
      for(const c of L) if(c.d.dr) for(const r of c.d.dr){ at(u,c); u.fillStyle=TINT[r.t][1]; u.fill(r.p); if(lv>2){ u.setLineDash([5/f,4/f]); u.lineWidth=1/f; u.strokeStyle='#6d8aa3'; u.stroke(r.p); u.setLineDash([]); } }
      for(const c of L) if(c.d.land){ at(u,c); u.fillStyle=C.land; u.fill(c.d.land); }
      const last=L===top||(lv===2&&c0(L)!=='c'); if(!last) continue;
      for(const c of L){ at(u,c); if(c.d.con&&lv>1){ u.strokeStyle='#5d86a8'; u.globalAlpha=lv>2?.75:.5; u.lineWidth=.9/f; u.stroke(c.d.con.p); u.globalAlpha=1; } if(c.d.coast){ u.strokeStyle=C.line; u.lineWidth=(lv>2?1.1:.7)/f; u.stroke(c.d.coast); } } }
    for(const L of order) for(const c of L){ at(u,c); if(L===top) for(const n of ['rtr','rtr2']) if(c.d[n]){ u.strokeStyle=C.route; u.globalAlpha=.75; u.lineWidth=(lv>2?1.6:1.3)/f; u.setLineDash([9/f,6/f]); u.stroke(c.d[n]); u.setLineDash([]); u.globalAlpha=1; }
      if(lv>3&&c.d.anc){ u.fillStyle='#7b2cbf18'; u.fill(c.d.anc.p); u.setLineDash([7/f,5/f]); u.strokeStyle='#7b2cbf'; u.lineWidth=1.6/f; u.stroke(c.d.anc.p); u.setLineDash([]); }
      if(lv>2) for(const n of ['br','brl']) for(const b of c.d[n]||[]){ u.fillStyle='#8d877a'; u.strokeStyle='#57524a'; u.lineWidth=(b.poly?1:3)/f; if(b.poly) u.fill(b.p); u.stroke(b.p); } }
    const sm=document.createElement('canvas'); sm.width=24; sm.height=14; const y=sm.getContext('2d',{willReadFrequently:true}); y.imageSmoothingEnabled=false; y.drawImage(under,0,0,24,14); const px=y.getImageData(0,0,24,14).data; let real=0; // is there any chart in view, or only gray?
    for(let i=0;i<px.length;i+=4) if(px[i+3]&&!(px[i]===230&&px[i+1]===233&&px[i+2]===234)) real++;
    if(!real){ flat(u); u.clearRect(0,0,W,H); }
    flat(o); labels(o,V,W,H,lv,order,top);
    const seen=order.flat(), wait=want.length+busy, got=real>0; return {under,over,V:{...V},W,H,k,ver,lv,state:lv<0?'far':got?(wait?'loading':'ok'):wait?'loading':fails>3?'fail':seen.length&&seen.some(c=>SETS[c.set].L.da&&!c.d.da)?'loading':'none'}; }
  const c0=L=>L.length?L[0].set:'';
  function labels(x,V,W,H,lv,order,top){ if(lv<1) return; const s=V.scale, P=(a,b)=>[a*s-V.ox,b*s-V.oy], on=(q,m=20)=>q[0]>-m&&q[0]<W+m&&q[1]>-m&&q[1]<H+m, boxes=[[0,0,...legendBox],[W-240,0,W,140],[0,H-40,120,H],[W-330,H-20,W,H]], seen=new Set();
    const free=(a,b,w,h)=>{ const q=[a-w/2,b-h/2,a+w/2,b+h/2]; if(q[0]<2||q[2]>W-2||q[1]<2||q[3]>H-2) return false; for(const o of boxes) if(q[0]<o[2]&&q[2]>o[0]&&q[1]<o[3]&&q[3]>o[1]) return false; boxes.push(q); return true; };
    const text=(t,q,font,col,o={})=>{ if(!on(q,0)) return; x.font=font+' '+FONT; const w=x.measureText(t).width; if(!free(q[0]+(o.left?w/2:0),q[1],w+(o.p||4),o.h||13)) return; x.textAlign=o.left?'left':'center'; x.textBaseline='middle'; x.lineWidth=3; x.lineJoin='round'; x.strokeStyle='rgba(255,255,255,.75)'; x.strokeText(t,q[0],q[1]); x.fillStyle=col; x.fillText(t,q[0],q[1]); };
    const once=(n,q)=>{ const k=n+Math.round(q[0]/3)+'_'+Math.round(q[1]/3); if(seen.has(k)) return false; seen.add(k); return true; }, every=(n,L=top)=>L.flatMap(c=>c.d[n]||[]);
    if(lv>1){ const tags=[], br=[...every('br'),...every('brl')].filter(b=>b.h).sort((a,b)=>b.h-a.h);
      for(const b of br){ const q=P(...b.m); if(!on(q)||(lv<3&&b.h<20&&!b.open)||tags.some(d=>d[2]===b.h&&Math.hypot(d[0]-q[0],d[1]-q[1])<60)) continue; tags.push([q[0],q[1],b.h]);
        let t=b.open?(lv<3?'opens':`opens · ${b.h} ft closed`):b.h+' ft'; if(lv>3&&b.name) t=b.name+' · '+t; x.font='600 12px '+FONT; const w=x.measureText(t).width+26; const dy=[0,-24,24,-48,48,72].find(d=>free(q[0],q[1]+d,w,21)); if(dy===undefined) continue; const y=q[1]+dy, a=q[0]-w/2+6;
        x.beginPath(); x.roundRect(q[0]-w/2,y-10,w,20,10); x.fillStyle=b.open?'#8a4b08':'#3b3f45'; x.strokeStyle='#fff'; x.lineWidth=1.5; x.fill(); x.stroke(); x.lineWidth=1.6; x.beginPath(); x.moveTo(a-1,y-3); x.lineTo(a+12,y-3); x.moveTo(a+1,y+4); x.arc(a+5.5,y+4,4.5,Math.PI,0); x.stroke(); x.fillStyle='#fff'; x.textAlign='left'; x.textBaseline='middle'; x.fillText(t,a+15,y+.5); }
      const ms=[]; for(const m of [...every('bcn'),...every('buoy')]){ const q=P(m.x,m.y); if(!on(q)||!once('m',q)) continue; if(lv<3&&(m.priv||ms.some(o=>Math.hypot(o.q[0]-q[0],o.q[1]-q[1])<11))) continue; ms.push({m,q}); }
      const r=lv<3?3.8:lv<4?5.2:7; for(const {m,q} of ms){ mark(x,q,m,r,lv>2); boxes.push([q[0]-r,q[1]-r,q[0]+r,q[1]+r]); }
      if(lv>2){ for(const l of every('light')){ const q=P(l.x,l.y); if(!on(q)||!once('l',q)) continue; x.save(); x.translate(q[0],q[1]); x.rotate(.6); x.beginPath(); x.moveTo(0,-4); x.lineTo(5,-20); x.quadraticCurveTo(0,-25,-5,-20); x.closePath(); x.globalAlpha=.55; x.fillStyle=l.col; x.fill(); x.restore(); if(lv>3&&l.t) text(l.t,[q[0],q[1]+27],'11px','#5a2a6a'); }
        for(const {m,q} of ms) if(m.t) text(m.t,[q[0]+r+4,q[1]],`700 ${lv>3?13:11.5}px`,m.lam===2?'#a4161a':'#0a6b33',{left:1,p:2}); } }
    const named=new Set(), name=(L,font,col)=>{ for(const [a,b,t] of L){ const q=P(a,b); if(named.has(t)||!on(q,0)) continue; named.add(t); text(t,q,font,col); } };
    if(lv>3) for(const c of top) if(c.d.anc) for(const m of c.d.anc.m) { const q=P(...m); if(once('a',q)) text('Charted anchorage',q,'600 12px','#6a1fae'); }
    if(lv<3) for(const L of order.slice().reverse()) name([...every('ta',L),...every('tp',L)],'600 13px','#4a463c');
    else { name(every('sna').filter(n=>!/special|ocean/i.test(n[2])),'italic 13px','#2f5f86'); name(every('lna'),'12px','#5d584b'); }
    if(lv>1) for(const L of order) if(L===top||c0(L)==='a'||c0(L)==='b') for(const c of L) if(c.d.con&&!(lv===2&&c.set==='a'&&(cells.get('b/'+Math.round(c.w/.25)+'/'+Math.round(c.s/.25))||{n:{}}).n.da)&&(lv<3||L===top)) for(const [a,b,v] of c.d.con.l){ const q=P(a,b); if(once('c',q)) text(v+' ft',q,'10.5px','#3f6b8f',lv>2?{p:40,h:30}:{p:70,h:45}); }
    if(lv>2) for(const [a,b,v] of every('snd')){ const q=P(a,b); if(once('s',q)) text(String(v),q,lv>3?'13px':'11.5px',v<6?'#123f66':'#4a6780',lv>3?{p:6,h:14}:{p:10,h:18}); } }
  function mark(x,q,m,s,foot){ x.fillStyle=m.lam===1?'#0f9d4a':m.lam===2?'#d62839':'#777'; x.strokeStyle='#fff'; x.lineWidth=1.4; x.beginPath(); if(m.lam===2){ x.moveTo(q[0],q[1]-s*1.15); x.lineTo(q[0]+s,q[1]+s*.8); x.lineTo(q[0]-s,q[1]+s*.8); x.closePath(); } else x.rect(q[0]-s*.85,q[1]-s*.85,s*1.7,s*1.7); x.fill(); x.stroke();
    if(foot&&m.buoy){ x.beginPath(); x.moveTo(q[0]-s*1.2,q[1]+s*1.6); x.lineTo(q[0]+s*1.2,q[1]+s*1.6); x.strokeStyle='#333'; x.stroke(); } }

  // while the map moves, the last picture is moved along; it is drawn anew when the map rests
  function picture(id,V,W,H,k){ let v=views.get(id); if(!v) views.set(id,v={}); const now=performance.now(), key=[V.scale,V.ox,V.oy,W,H,k].join();
    if(v.key!==key){ v.key=key; v.moved=now; } const fresh=v.p&&v.made===key; if(fresh&&v.p.ver===ver) return v.p;
    const left=Math.max(v.moved+120,(fresh?v.built+200:0))-now; if(!v.p||left<=0){ v.p=build(V,W,H,k); v.made=key; v.built=performance.now(); return v.p; }
    clearTimeout(v.t); v.t=setTimeout(()=>onChange(),left+5); return v.p; }
  function draw(ctx,id,V,W,H,k,part){ const p=picture(id,V,W,H,k); if(!p) return; const f=V.scale/p.V.scale; if(part==='over'&&Math.abs(Math.log2(f))>.6) return; ctx.drawImage(p[part],p.V.ox*f-V.ox,p.V.oy*f-V.oy,p.W*f,p.H*f); }
  function note(id,map){ const v=views.get(id), p=v&&v.p, s=`Showing the ${map} map.`; return !p?'':{far:'Zoom in to see the NOAA chart. '+s,none:'NOAA has no chart data here. '+s,fail:"NOAA's chart service can't be reached. "+s}[p.state]||''; }
  function outside(id,V,W,H,k){ return /far|none|fail/.test(picture(id,V,W,H,k).state); }
  trim();
  return {draw,note,outside,legend:[0,1,2,3,WIDE].map((t,i)=>[TINT[t][1],['dries at low tide','under 6 ft','6–12 ft','12–18 ft','depth not detailed'][i]]),route:C.route,retry(){ fails=0; for(const c of cells.values()) for(const n in c.bad) if(c.bad[n]>1) c.bad[n]=0; ver++; },set legend_(b){ legendBox=b; },set onChange(f){ onChange=f; },get busy(){ return want.length+busy; },levelOf,_cells:cells};
})();
