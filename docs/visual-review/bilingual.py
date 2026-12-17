"""Write English-first, standalone visual reports with an optional French view."""
import json
from pathlib import Path
import re
from bs4 import BeautifulSoup, Comment

SWITCH = """
<style>.bs-lang{display:flex;justify-content:flex-end;gap:6px;margin-bottom:12px}
.bs-lang button{font:15px system-ui;color:#faf3e6;background:#192831;border:1px solid #6c8691;cursor:pointer;padding:7px 12px;border-radius:6px}
.bs-lang button[aria-pressed=true]{color:#102026;background:#91ded0}</style>
<div class="bs-lang" role="group" aria-label="Language / Langue"><button lang="en">English</button><button lang="fr">Français</button></div>
"""
SCRIPT = """
<script id="bs-language">
(()=>{
 const fr=DICTIONARY;
 const items=[];
 const walker=document.createTreeWalker(document.body,NodeFilter.SHOW_TEXT);
 while(walker.nextNode()){
   const n=walker.currentNode;
   if(n.parentElement.closest('script,style,.bs-lang'))continue;
   const key=n.data.trim();
   if(Object.hasOwn(fr,key))items.push([n,n.data,n.data.replace(key,()=>fr[key])]);
 }
 const attrs=[...document.querySelectorAll('[alt]')].map(e=>[e,e.alt,fr[e.alt]||e.alt]);
 const title=document.title;
 const buttons=document.querySelectorAll('.bs-lang button');
 function set(lang){
   document.documentElement.lang=lang;
   const french=lang==='fr';
   document.title=french?(fr[title]||title):title;
   for(const [n,en,f] of items){
     n.data=french?f:en;
     if(n.parentElement.tagName==='TEXTAREA')n.parentElement.value=n.data;
   }
   for(const [e,en,f] of attrs)e.alt=french?f:en;
   const active=document.querySelector('button[data-img][aria-pressed=true]');
   if(active)document.getElementById('display').alt=active.textContent;
   for(const button of buttons)button.setAttribute('aria-pressed',String(button.lang===lang));
   for(const link of document.querySelectorAll('a[href]')){
     if(link.getAttribute('href').startsWith('PROMPTS'))link.href=french?'PROMPTS_FR.md':'PROMPTS.md';
     if(link.getAttribute('href').includes('.html')){const u=new URL(link.href);u.searchParams.set('lang',lang);link.href=u.href}
   }
   try{localStorage.setItem('brokenSky.language',lang)}catch{}
 }
 for(const button of buttons)button.onclick=()=>{
   set(button.lang);
   try{const u=new URL(location.href);u.searchParams.set('lang',button.lang);history.replaceState(null,'',u)}catch{}
 };
 let lang=new URL(location.href).searchParams.get('lang');
 try{lang=lang||localStorage.getItem('brokenSky.language')}catch{}
 set(lang==='fr'?'fr':'en');
})();
</script>"""

def localize(path):
    path=Path(path)
    body=path.read_text(encoding='utf-8-sig')
    if 'id="bs-language"' in body:
        return
    mapping=json.loads(Path(__file__).with_name('gallery_en.json').read_text('utf8'))
    translations={}
    def english(text):
        key=text.strip()
        value=mapping.get(key)
        if value is None:
            value=re.sub(r'^(\d+) pixels différents',r'\1 different pixels',key)
            for before,after in [('Base · ','Baseline · '),('Variante · ','Candidate · '),
                                 (' avant et après',' before and after'),('vues identiques','identical views'),('Même binaire de jeu','Same binary'),
                                 ('Binaires de jeu différents','Different binaries')]:
                value=value.replace(before,after)
            value=re.sub(r'(\d+) vues par passage',r'\1 views per run',value)
        if value==key:return text
        translations[value]=key
        return text.replace(key,value)
    doc=BeautifulSoup(body,'html.parser')
    doc.html['lang']='en'
    for n in list(doc.find_all(string=True)):
        if n.parent.name not in ('script','style','[document]') and not isinstance(n,Comment) and n.strip():
            n.replace_with(english(str(n)))
    for tag in doc.select('[alt]'):
        tag['alt']=english(tag['alt'])
    first=doc.find(['header','small','h1'])
    first.insert_before(BeautifulSoup(SWITCH,'html.parser'))
    data=json.dumps(translations,ensure_ascii=False).replace('<','\\u003c')
    doc.html.append(BeautifulSoup(SCRIPT.replace('DICTIONARY',data),'html.parser'))
    path.write_text(str(doc),encoding='utf8')

