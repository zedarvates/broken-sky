process.chdir(__dirname)
const fs=require('node:fs'),vm=require('node:vm'),assert=require('node:assert/strict')
const script=fs.readFileSync('index.html','utf8').split('<script>')[1].split('</script>')[0]
const plan=JSON.parse(fs.readFileSync('bs_caldeira_xl.json','utf8'))
const nodes={},noop=()=>{}
const ctx=new Proxy({createRadialGradient:()=>({addColorStop:noop})},{get:(o,k)=>o[k]||noop})
function node(){return {hidden:false,open:true,replaceChildren:noop,add:noop,getContext:()=>ctx,getBoundingClientRect:()=>({left:0,top:0,width:960,height:960})}}
const env={assert,console,setImmediate,structuredClone,plan,location:{protocol:'http:',hash:'#rank'},sessionStorage:{calderaUE:'existing'},setInterval:noop,Option:function(){},document:{getElementById:k=>nodes[k]??=node(),createElement:node}}
const state={plan,name:'Test',version:1,cap:5,scores:[],admin:true,role:'admin',history:[],rules:{weight:100,limit:10,bonus:50}}
env.fetch=async()=>({json:async()=>state})
vm.runInNewContext(script+`
;(async()=>{
 await new Promise(setImmediate);assert.equal($('error').textContent,undefined)
 assert.equal($('rank').hidden,false)
 assert.equal($('settings').hidden,false)
 assert.equal($('weight').value,100)
 $('target').value='0'
 $('map').onclick({clientX:470,clientY:870})
 assert.equal(draft.levels[0].markers[0].z,43)
 assert.equal(state.plan.levels[0].markers[0].z,44)
 resetDraft()
 assert.equal(draft.levels[0].markers[0].z,44)
 state.role='gm';state.admin=false;render()
 assert.equal($('settings').hidden,true)
 assert.equal($('access').hidden,false)
 state.role='';render()
 assert.equal($('access').hidden,true)
 console.log('MRV_PASS panel')
})()
`,env)
