process.chdir(__dirname)
const fs=require('node:fs'),vm=require('node:vm'),assert=require('node:assert/strict')
const script=fs.readFileSync('bosses.html','utf8').split('<script>')[1].split('</script>')[0]
const nodes={}
const node=()=>({replaceChildren(){},append(){},prepend(){}})
const env={assert,structuredClone,location:{protocol:'file:'},document:{getElementById:k=>nodes[k]??=node(),createElement:node}}
vm.runInNewContext(script+`
let a={cells:[144,145],delay:1200,count:2,interval:800}
let p=current().phases[0]
zones(p)[0]=a;valid(list)
assert.equal(uoProfile().phases[0].patterns,undefined)
assert.throws(()=>validateZone({...a,count:9}))
assert.throws(()=>validateZone({...a,cells:[144,144]}))
up(0,1);assert.equal(p.patterns[1],a)
removeSkill(0,0);assert.equal(p.patterns[0],a)
addSkill(0);assert.equal(p.patterns.at(-1),null)
valid(list)
refreshZone=()=>{}
edit={allowed:new Set(Array.from({length:289},(_,i)=>i)),center:144,dir:0,cells:new Set()}
$('radius').value='2'
for(const [shape,count] of Object.entries({disk:13,ring:12,cone:5,beam:3,cross:9})){
 $('shape').value=shape;stamp();assert.equal(edit.cells.size,count,shape)
}
$('shape').value='beam';$('rotate').onclick();assert(edit.cells.has(146))
$('shape').value='brush';$('rotate').onclick();assert(edit.cells.has(178))
`,env)
console.log('MRV_PASS editor')
