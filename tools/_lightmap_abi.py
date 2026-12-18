"""Independent raw/normalized oracles for the DOS lighting call observer.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from fractions import Fraction
import math


def cases(contract):
    lines = ['static void lm_abi_cases(void) {']
    count = 0
    boundary = [0,1,255,256,65019,65020,65021,65023,65024,65279,65280,65281,65536,1 << 20]
    for size in (len(boundary),0,-1):
        active = max(size,0)
        lines += ['{ static const unsigned input[]='+contract.array(boundary)+';',
                  'static const unsigned want[]='+contract.array(list(map(contract.norm,boundary)))+';',
                  f'unsigned args[9]={{(unsigned)blocklights,(unsigned){size}}};',
                  f'case_name="abi-normalize-{size}"; reset(14,1,1,0,0,0);',
                  f'memcpy(blocklights,input,{active}*sizeof(unsigned));',
                  '(void)lm_abi_invoke((void (*)(void))LM_ABI_NORMALIZE,args);',
                  f'verify(want,{active}); }}']
        count += 1
    for size in (1,2,3,4,5,17,289):
        for maps in (2,3,4):
            data = contract.samples(size,2); adj = [0,22,264,550]
            raw = [2048+sum(data[p*size+i]*adj[p] for p in range(maps)) for i in range(size)]
            lines += ['{ static const unsigned want[]='+contract.array(list(map(contract.norm,raw)))+';',
                      'int adj[4]={0,22,264,550};',
                      f'unsigned args[9]={{(unsigned)blocklights,(unsigned)sample_data,{size},{maps},2048,(unsigned)adj}};',
                      f'case_name="abi-fused-{size}-{maps}"; reset({size if size<18 else 17},{1 if size<18 else 17},{maps},8,2,0);',
                      '(void)lm_abi_invoke((void (*)(void))LM_ABI_FUSED,args);',
                      f'verify(want,{size}); }}']
            count += 1
    # Exactly represented binary fractions; expectations do not use target FP.
    scenarios = [(0,Fraction(0),Fraction(8),8,0),(0,Fraction(0),Fraction(24),8,0),
                 (0,Fraction(0),Fraction(97,4),8,0),(19,Fraction(3,4),Fraction(40),0,0),
                 (-17,Fraction(-3,4),Fraction(40),0,0),(0,Fraction(65,4),Fraction(40),0,0),
                 (0,Fraction(0),Fraction(512),0,0),(0,Fraction(0),Fraction(512),0,1)]
    for width,height in ((1,1),(2,1),(3,2),(4,3),(5,3),(17,17)):
        for index,(local_s,local_t,radius,minimum,all_lit) in enumerate(scenarios):
            size = width*height; limit = math.ceil(radius-minimum); irad = int(radius*256)
            expected = [2048+i*13 for i in range(size)]; contributed = False
            for t in range(height):
                for s in range(width):
                    dx = abs(local_s-16*s); dy = abs(int(local_t-16*t))
                    distance = max(dx,dy)+min(dx,dy)//2
                    if distance < limit:
                        expected[t*width+s] += irad-distance*256; contributed = True
            lines += ['{ static const unsigned want[]='+contract.array(expected)+';',
                      f'float local_s={contract.cfloat(local_s)},local_t={contract.cfloat(local_t)}; unsigned value, i;',
                      f'unsigned args[9]={{(unsigned)blocklights,{width},{height},0,0,0,0,0,0}};',
                      f'case_name="abi-samples-{width}x{height}-{index}"; reset({width},{height},1,0,0,0);',
                      f'for(i=0;i<{size};++i) blocklights[i]=2048+i*13;',
                      '#ifdef NQ_LIGHTMAP_ASM_LEAVES',
                      f'args[3]=(unsigned)(int)local_s; args[4]=(unsigned)(int)local_t; args[6]={limit}; args[7]={irad}; args[8]={all_lit};',
                      'memcpy(&args[5],&local_t,sizeof(local_t));',
                      '#else',
                      'memcpy(&args[3],&local_s,sizeof(local_s)); memcpy(&args[4],&local_t,sizeof(local_t));',
                      f'args[5]={limit}; args[6]={irad};','#endif',
                      'value=lm_abi_invoke((void (*)(void))LM_ABI_SAMPLES,args);',
                      f'verify(want,{size});',
                      '#ifdef NQ_LIGHTMAP_ASM_LEAVES',
                      f'REQUIRE((value!=0)=={int(contributed)},"ABI sample contribution mismatch");',
                      '#else',f'REQUIRE(value=={int(contributed)},"ABI sample contribution mismatch");','#endif','}']
            count += 1
    base = contract.case('abi-build',maps=2,ambient=8)
    lines += ['{ static const unsigned want[]='+contract.array(base['expected'])+';',
              'static const int weights[4]={256,264,22,550};',
              'unsigned args[9]={0}; case_name="abi-build"; reset(3,2,2,8,0,0);',
              'memcpy(r_drawsurf.lightadj,weights,sizeof(weights));',
              '(void)lm_abi_invoke(R_BuildLightMap,args); verify(want,6); }',
              '{ unsigned args[9]={0}; unsigned i; case_name="abi-animation";',
              'memset(cl_lightstyle,0,sizeof(cl_lightstyle)); cl.time=0;',
              'cl_lightstyle[0].length=2; strcpy(cl_lightstyle[0].map,"az");',
              '(void)lm_abi_invoke(R_AnimateLight_C,args);',
              'REQUIRE(d_lightstylevalue[0]==0,"ABI animation first style mismatch");',
              'for(i=1;i<MAX_LIGHTSTYLES;++i) REQUIRE(d_lightstylevalue[i]==256,"ABI animation default mismatch");',
              '++checks; }','}']
    return '\n'.join(lines)+'\n',count+2
