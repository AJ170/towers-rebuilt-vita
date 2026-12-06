"""Every hook (function pointer in a *Hooks struct of src/game) that some code calls and nothing fills:
how the gaps between the ported parts are found. Run from the repository root."""
import re,glob
src={f:open(f,encoding='utf-8').read() for f in glob.glob('src/**/*.[ch]',recursive=True)}
allt='\n'.join(src.values())
for f,t in sorted(src.items()):
    if not f.endswith('.h'): continue
    for m in re.finditer(r'typedef struct(?: \w+)? \{((?:[^{}]|\{[^{}]*\})*)\} (\w*Hooks)\s*;(.*?)extern \2 (\w+);',t,re.S):
        body,ty,_,var=m.groups()
        names=re.findall(r'\(\*(\w+)\)\s*\(',body)
        out=[]
        for n in names:
            used=re.search(r'\b%s\.%s\b(?!\s*=[^=])'%(var,n),allt)
            filled=re.search(r'\b%s\.%s\s*=[^=]'%(var,n),allt) or re.search(r'\.%s\s*=\s*\w+'%n,allt) and re.search(r'%s\s*=\s*\{[^;]*\.%s\s*='%(var,n),allt)
            if used and not filled: out.append(n)
        print(var,':',' '.join(out) or '-')
