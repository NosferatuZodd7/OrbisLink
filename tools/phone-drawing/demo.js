{ // The page in one file: the pretend PC answers in the page's own window, and nothing leaves it.
const sim=makeSim(()=>Date.now());window.demoSim=sim;
const pic=(u)=>{const p=new URL(u,'http://x'),q=p.searchParams;let s;
 if(p.pathname==='/api/library/cover'){const[a,t]=q.get('v').split('~');s=cover(a,+t);}
 else{const o=sim.api('GET','/api/captures').data.items[+q.get('id').slice(1)],[k,v]=o.art.split('~');s=scene(k,v);}
 return'data:image/svg+xml;charset=utf-8,'+encodeURIComponent(s);};
const d=Object.getOwnPropertyDescriptor(HTMLImageElement.prototype,'src');
Object.defineProperty(HTMLImageElement.prototype,'src',{...d,set(u){d.set.call(this,/^\/api\//.test(u)?pic(u):u);}});
const real=window.fetch.bind(window);
window.fetch=(u,o={})=>{if(!/^\/api\//.test(u))return real(u,o);const a=sim.api(o.method||'GET',u,o.body?JSON.parse(o.body):{});
 return new Promise((ok)=>setTimeout(()=>ok(new Response(JSON.stringify(a.data),{status:a.status,headers:{'Content-Type':'application/json'}})),60));};
// No film is carried here: the picture stands still and the time passes.
{const film=document.getElementById('film');let at=0,all=0,on=0;const say=(...n)=>n.forEach((x)=>film.dispatchEvent(new Event(x)));
const halt=()=>{clearInterval(on);on=0;};
Object.defineProperties(film,{src:{configurable:true,set(u){halt();const o=sim.api('GET','/api/captures').data.items[+new URL(u,'http://x').searchParams.get('id').slice(1)];all=o.length;at=0;film.poster=pic(u);say('durationchange');}},
 duration:{get:()=>all},currentTime:{get:()=>at,set(t){at=t;say('seeked','timeupdate');}},paused:{get:()=>!on},buffered:{get:()=>({length:1,end:()=>Math.min(all,at+30)})}});
film.load=halt;film.pause=()=>{if(on){halt();say('pause');}};
film.play=()=>{if(at>=all-.2)at=0;if(!on)on=setInterval(()=>{at=Math.min(all,at+.25);say('timeupdate');if(at>=all){halt();say('pause','ended');}},250);say('play');return Promise.resolve();};}
document.addEventListener('click',(e)=>{if(e.target.closest('#viewer-save')){e.preventDefault();setTimeout(()=>{document.getElementById('viewer-note').textContent='Neste exemplo não há nada para guardar.';});}},true);
// A chosen file is only counted: nothing of it is read or sent.
window.XMLHttpRequest=class{constructor(){this.upload={};this.status=0;}open(m,u){this.u=u;}setRequestHeader(){}
 abort(){clearInterval(this.t);this.onabort&&this.onabort();}
 send(f){let p=0;this.t=setInterval(()=>{p=Math.min(1,p+.06);this.upload.onprogress&&this.upload.onprogress({lengthComputable:true,loaded:f.size*p,total:f.size});
  if(p>=1){clearInterval(this.t);const a=sim.api('POST',this.u,{size:f.size});this.status=a.status;this.responseText=JSON.stringify(a.data);this.onload();}},110);}};
const pick=document.getElementById('demo'),all=[...pick.querySelectorAll('button')];
let want=location.hash.slice(1);if(!want)try{want=sessionStorage.demoScene||'';}catch(e){}
const known=all.some((x)=>x.value===want);if(!known)want='busy';
let askFirst=false;try{askFirst=!!sessionStorage.demoAsk;}catch(e){}
sim.set(want,askFirst);sim.api('POST','/api/login',{code:'123456'});if(want==='login')sim.set(want);
for(const one of all)one.addEventListener('click',()=>{try{sessionStorage.demoScene=one.value;sessionStorage.demoAsk=1;}catch(e){}location.hash=one.value;location.reload();});
document.addEventListener('click',(e)=>{if(e.target.closest('#logout')){e.preventDefault();e.stopImmediatePropagation();pick.showModal();}},true);
if(!known)pick.showModal();
}
