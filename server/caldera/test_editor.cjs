process.chdir(__dirname)
const fs=require('node:fs'),vm=require('node:vm'),assert=require('node:assert/strict')
const script=fs.readFileSync('bosses.html','utf8').split('<script>')[1].split('</script>')[0]
const nodes={}
const node=()=>({replaceChildren(){},append(){},prepend(){},click(){}})
const env={assert,console,structuredClone,location:{protocol:'file:'},document:{getElementById:k=>nodes[k]??=node(),createElement:node},expected:JSON.parse(fs.readFileSync('bosses.json','utf8')),Blob,URL:{createObjectURL:b=>{env.file=b;return 'blob:test'}},setTimeout(){}}
vm.runInNewContext(script+`
assert.equal(JSON.stringify(list),JSON.stringify(expected))
assert.equal(sim.hp,500)
adds(1,1)
strike();strike();strike()
assert.equal(sim.hp,320);assert.equal(sim.cost,5)
strike();strike();strike()
assert.equal(sim.i,2);assert.equal(sim.cost,11.25)
strike();assert.equal(sim.hp,0)
addPhase();assert.equal(current().phases.length,4)
addPhase();download(true);assert.match($('msg').textContent,/trois phases/);removePhase(4);removePhase(3);up(0,1);assert.equal(current().phases[0].abilities[0],'charge')
let next=findProfile(JSON.parse(JSON.stringify(current())))
valid(next);next[3].phases[1].hp_threshold_pct=100
assert.throws(()=>valid(next))
download(false)
`,env)
env.file.text().then(text=>{
 const pack=JSON.parse(text);assert.equal(pack.length,4)
 vm.runInNewContext('download(true)',env)
 return env.file.text().then(one=>{assert.deepEqual(JSON.parse(one),pack[3]);console.log('MRV_PASS editor')})
})
