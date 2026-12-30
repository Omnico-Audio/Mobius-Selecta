// Records what Polly's own engine plays for truncate / cadence / free lanes
const E=require(process.argv[2])  // path to polly-selecta/prototype/src/engine.js;
const out=[]; 
for (const len of [3,5,7,11,13,16]) for (const div of [4,3]) for (const bars of [8,32]) for (const policy of ['truncate','cadence','free']) {
  const lane=E.newLane(0); lane.len=len; lane.div=div; lane.reset={policy,frameBars:bars};
  const ev=E.laneEvents(lane,0,bars*4*2,120,{subs:false});
  out.push([len,div,bars,policy==='truncate'?0:policy==='cadence'?1:2,ev.length,...ev.map(e=>Math.round(e.b*840)+':'+e.idx)].join(' '));
}
console.log(out.join('\n'));
