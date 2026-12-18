/* SPDX-License-Identifier: GPL-2.0-or-later
 * Exhaustive host payload oracle. No TMU/GPU or external assets.
 */
#include "nq_texture.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static int power(uint32_t n)
{
    unsigned i;
    for (i=0; i<9; ++i) if (n == (1U<<i)) return 1;
    return 0;
}

static nq_tex_palette_t palette;
static nq_tex_translation_t translation;
static nq_tex_source_t sources[NQ_TEX_MAX_LEVELS];
static uint8_t pixels[100000], original[100000], converted[180002], expected[180002];
static uint16_t reference(uint32_t index, nq_tex_format_t format, int mask, int translated)
{
    uint32_t k=translated ? translation.index[index] : index;
    if(format==NQ_TEX_INDEX8) return (uint16_t)k;
    if(format==NQ_TEX_ARGB1555 && (int)index==mask) return 0;
    if(format==NQ_TEX_RGB565)
        return (uint16_t)(palette.rgb[k][0]/8U*2048U + palette.rgb[k][1]/4U*32U + palette.rgb[k][2]/8U);
    return (uint16_t)(32768U + palette.rgb[k][0]/8U*1024U + palette.rgb[k][1]/8U*32U + palette.rgb[k][2]/8U);
}
static void prepare(const nq_tex_plan_t *plan)
{
    uint32_t i,x,y,offset=0;
    memset(pixels,0xe3,sizeof(pixels));
    for(i=0;i<plan->count;++i) {
        const nq_tex_level_t *level=&plan->levels[i];
        sources[i].pixels=pixels+offset; sources[i].stride=level->width+3;
        sources[i].capacity=(level->height-1)*sources[i].stride+level->width;
        for(y=0;y<level->height;++y) for(x=0;x<level->width;++x)
            pixels[offset+y*sources[i].stride+x]=(uint8_t)(17*x+7*y+13*i);
        offset+=sources[i].capacity+7;
        assert(offset<sizeof(pixels));
    }
    memcpy(original,pixels,sizeof(pixels));
}
static void unchanged(nq_tex_result_t result, nq_tex_result_t wanted)
{
    assert(result==wanted && !memcmp(converted,expected,sizeof(converted)));
}
static void conversion_tests(void)
{
    nq_tex_plan_t plan,bad;
    nq_tex_table_t table,bad_table,prior;
    uint32_t i,j,w,h,n,f,mask_index,count=0;
    static const int masks[4]={-1,0,127,255};
    union { nq_tex_palette_t palette; nq_tex_translation_t translation;
        nq_tex_table_t table; nq_tex_plan_t plan;
        nq_tex_source_t sources[NQ_TEX_MAX_LEVELS]; uint8_t bytes[4096]; } alias;
    uint8_t alias_before[4096];
    for(i=0;i<256;++i) {
        palette.rgb[i][0]=(uint8_t)i; palette.rgb[i][1]=(uint8_t)(255-i);
        palette.rgb[i][2]=(uint8_t)(i*73); translation.index[i]=(uint8_t)(255-i);
    }
    translation.index[1]=255; translation.index[255]=1;
    for(f=0;f<3;++f) for(j=0;j<2;++j) for(mask_index=0;mask_index<(f==2?4U:1U);++mask_index) {
        int mask=masks[mask_index];
        assert(!NQ_TextureBuildTable((nq_tex_format_t)f,f?&palette:0,j?&translation:0,mask,&table));
        for(i=0;i<256;++i) assert(table.texel[i]==reference(i,(nq_tex_format_t)f,mask,(int)j));
    }
    for(w=1;w<=256;w*=2) for(h=1;h<=256;h*=2) if(w<=8*h && h<=8*w) for(f=0;f<3;++f) {
        uint32_t max=w>h?w:h, levels=1;
        while(max>1) {max/=2; ++levels;}
        for(n=1;n<=levels;++n) {
            uint32_t offset=1,level,x,y;
            int mask=f==NQ_TEX_ARGB1555 ? 255 : -1;
            assert(!NQ_TexturePlan(w,h,n,(nq_tex_format_t)f,&plan)); prepare(&plan);
            assert(!NQ_TextureBuildTable((nq_tex_format_t)f,f?&palette:0,&translation,mask,&table));
            memset(converted,0xa5,sizeof(converted)); memset(expected,0xa5,sizeof(expected));
            for(level=0;level<n;++level) for(y=0;y<plan.levels[level].height;++y) for(x=0;x<plan.levels[level].width;++x) {
                uint16_t value=reference((17*x+7*y+13*level)&255U,(nq_tex_format_t)f,mask,1);
                expected[offset++]=(uint8_t)(value%256U);
                if(f) expected[offset++]=(uint8_t)(value/256U);
            }
            assert(offset==plan.bytes+1);
            assert(!NQ_TextureConvert(&plan,sources,&table,converted+1,plan.bytes));
            assert(!memcmp(converted,expected,sizeof(converted)) && !memcmp(pixels,original,sizeof(pixels)));
            ++count;
        }
    }
    assert(!NQ_TexturePlan(16,16,4,NQ_TEX_RGB565,&plan)); prepare(&plan);
    assert(!NQ_TextureBuildTable(NQ_TEX_RGB565,&palette,0,-1,&table));
    memset(converted,0x6d,sizeof(converted)); memcpy(expected,converted,sizeof(converted));
    unchanged(NQ_TextureConvert(&plan,sources,&table,converted,plan.bytes-1),NQ_TEX_CAPACITY);
    for(i=0;i<plan.count;++i) {
        uint32_t capacity=sources[i].capacity,stride=sources[i].stride;
        const uint8_t *source=sources[i].pixels;
        sources[i].capacity=capacity-1;
        unchanged(NQ_TextureConvert(&plan,sources,&table,converted,sizeof(converted)),NQ_TEX_CAPACITY);
        sources[i].capacity=capacity; sources[i].stride=0;
        unchanged(NQ_TextureConvert(&plan,sources,&table,converted,sizeof(converted)),NQ_TEX_INVALID);
        sources[i].stride=stride; sources[i].pixels=0;
        unchanged(NQ_TextureConvert(&plan,sources,&table,converted,sizeof(converted)),NQ_TEX_INVALID);
        sources[i].pixels=converted;
        unchanged(NQ_TextureConvert(&plan,sources,&table,converted,sizeof(converted)),NQ_TEX_OVERLAP);
        sources[i].pixels=source;
    }
    sources[0].stride=UINT32_MAX;
    unchanged(NQ_TextureConvert(&plan,sources,&table,converted,sizeof(converted)),NQ_TEX_INVALID);
    prepare(&plan); sources[0].pixels=(const uint8_t *)(UINTPTR_MAX-1U);
    unchanged(NQ_TextureConvert(&plan,sources,&table,converted,sizeof(converted)),NQ_TEX_INVALID);
    prepare(&plan);
    for(i=0;i<5;++i) {
        bad=plan;
        if(i==0) bad.count=0;
        if(i==1) bad.count=10;
        if(i==2) bad.bytes++;
        if(i==3) bad.levels[3].offset++;
        if(i==4) bad.levels[2].width++;
        unchanged(NQ_TextureConvert(&bad,sources,&table,converted,sizeof(converted)),NQ_TEX_INVALID);
    }
    bad_table=table; bad_table.format=NQ_TEX_INDEX8;
    unchanged(NQ_TextureConvert(&plan,sources,&bad_table,converted,sizeof(converted)),NQ_TEX_INVALID);
    unchanged(NQ_TextureConvert(0,sources,&table,converted,sizeof(converted)),NQ_TEX_INVALID);
    unchanged(NQ_TextureConvert(&plan,0,&table,converted,sizeof(converted)),NQ_TEX_INVALID);
    unchanged(NQ_TextureConvert(&plan,sources,0,converted,sizeof(converted)),NQ_TEX_INVALID);
    assert(NQ_TextureConvert(&plan,sources,&table,0,0)==NQ_TEX_INVALID);
    assert(NQ_TextureConvert(&plan,sources,&table,(uint8_t *)(UINTPTR_MAX-1U),UINT32_MAX)==NQ_TEX_INVALID);
    for(i=0;i<3;++i) {
        nq_tex_result_t result;
        memset(alias.bytes,0xd2,sizeof(alias.bytes));
        if(i==0) alias.plan=plan;
        if(i==1) alias.table=table;
        if(i==2) memcpy(alias.sources,sources,plan.count*sizeof(*sources));
        memcpy(alias_before,alias.bytes,sizeof(alias.bytes));
        result=NQ_TextureConvert(i==0?&alias.plan:&plan,i==2?alias.sources:sources,
            i==1?&alias.table:&table,alias.bytes,sizeof(alias.bytes));
        assert(result==NQ_TEX_OVERLAP && !memcmp(alias_before,alias.bytes,sizeof(alias.bytes)));
    }
    assert(!NQ_TexturePlan(16,16,4,NQ_TEX_INDEX8,&plan)); prepare(&plan);
    assert(!NQ_TextureBuildTable(NQ_TEX_INDEX8,0,0,-1,&table)); table.texel[0]=256;
    unchanged(NQ_TextureConvert(&plan,sources,&table,converted,sizeof(converted)),NQ_TEX_INVALID);
    memset(&table,0xc4,sizeof(table)); prior=table;
    assert(NQ_TextureBuildTable(NQ_TEX_RGB565,0,0,-1,&table)==NQ_TEX_INVALID && !memcmp(&table,&prior,sizeof(table)));
    assert(NQ_TextureBuildTable(NQ_TEX_INDEX8,0,0,255,&table)==NQ_TEX_INVALID && !memcmp(&table,&prior,sizeof(table)));
    assert(NQ_TextureBuildTable(NQ_TEX_ARGB1555,&palette,0,256,&table)==NQ_TEX_INVALID && !memcmp(&table,&prior,sizeof(table)));
    assert(NQ_TextureBuildTable((nq_tex_format_t)99,&palette,0,-1,&table)==NQ_TEX_INVALID && !memcmp(&table,&prior,sizeof(table)));
    assert(NQ_TextureBuildTable(NQ_TEX_RGB565,&palette,0,-1,0)==NQ_TEX_INVALID);
    alias.palette=palette; memcpy(alias_before,alias.bytes,sizeof(alias.bytes));
    assert(NQ_TextureBuildTable(NQ_TEX_RGB565,&alias.palette,0,-1,&alias.table)==NQ_TEX_OVERLAP &&
        !memcmp(alias_before,alias.bytes,sizeof(alias.bytes)));
    alias.translation=translation; memcpy(alias_before,alias.bytes,sizeof(alias.bytes));
    assert(NQ_TextureBuildTable(NQ_TEX_INDEX8,0,&alias.translation,-1,&alias.table)==NQ_TEX_OVERLAP &&
        !memcmp(alias_before,alias.bytes,sizeof(alias.bytes)));
    printf("Native texture conversion host PASS: %lu chains, all palette indices, coverage/translation, preflight/overlap/overflow\n",(unsigned long)count);
}
int main(void)
{
    struct { uint32_t pre; nq_tex_plan_t plan; uint32_t post; } guard;
    uint32_t w,h,n,f,i,count=0,rejected=0;
    guard.pre=0x4863df00U; guard.post=0x3df04860U;
    for(w=1;w<=256;++w) for(h=1;h<=256;++h) for(f=0;f<3;++f) for(n=0;n<=10;++n) {
        uint64_t bytes=0;
        uint32_t maximum=w>h?w:h, available=0;
        int expected;
        for(i=0;i<9;++i) if ((1U<<i)<=maximum) ++available;
        expected=power(w) && power(h) && (uint64_t)w<=8*(uint64_t)h &&
            (uint64_t)h<=8*(uint64_t)w && n && n<=available;
        guard.plan.count=99; guard.plan.bytes=99;
        if (!expected) {
            assert(NQ_TexturePlan(w,h,n,(nq_tex_format_t)f,&guard.plan)==NQ_TEX_INVALID);
            assert(!guard.plan.count && !guard.plan.bytes); ++rejected;
        } else {
            assert(NQ_TexturePlan(w,h,n,(nq_tex_format_t)f,&guard.plan)==NQ_TEX_OK);
            assert(guard.plan.format==(nq_tex_format_t)f && guard.plan.count==n);
            for(i=0;i<n;++i) {
                uint32_t x=(w>>i)?(w>>i):1U, y=(h>>i)?(h>>i):1U;
                uint64_t size=(uint64_t)x*y*(f?2:1);
                const nq_tex_level_t *level=&guard.plan.levels[i];
                assert(level->width==x && level->height==y && level->offset==bytes && level->bytes==size);
                bytes+=size;
            }
            assert(guard.plan.bytes==bytes); ++count;
        }
        assert(guard.pre==0x4863df00U && guard.post==0x3df04860U);
    }
    assert(!NQ_TexturePlan(256,256,9,NQ_TEX_INDEX8,&guard.plan) && guard.plan.bytes==87381);
    assert(!NQ_TexturePlan(256,256,9,NQ_TEX_RGB565,&guard.plan) && guard.plan.bytes==174762);
    assert(!NQ_TexturePlan(256,32,9,NQ_TEX_ARGB1555,&guard.plan) && guard.plan.bytes==21854);
    assert(!NQ_TexturePlan(16,16,4,NQ_TEX_INDEX8,&guard.plan) && guard.plan.bytes==340);
    assert(NQ_TexturePlan(0,16,1,NQ_TEX_INDEX8,&guard.plan)==NQ_TEX_INVALID);
    assert(NQ_TexturePlan(16,0,1,NQ_TEX_INDEX8,&guard.plan)==NQ_TEX_INVALID);
    assert(NQ_TexturePlan(UINT32_MAX,16,1,NQ_TEX_INDEX8,&guard.plan)==NQ_TEX_INVALID);
    assert(NQ_TexturePlan(16,UINT32_MAX,1,NQ_TEX_INDEX8,&guard.plan)==NQ_TEX_INVALID);
    assert(NQ_TexturePlan(16,16,UINT32_MAX,NQ_TEX_INDEX8,&guard.plan)==NQ_TEX_INVALID);
    assert(NQ_TexturePlan(16,16,1,(nq_tex_format_t)-1,&guard.plan)==NQ_TEX_INVALID);
    assert(NQ_TexturePlan(16,16,1,(nq_tex_format_t)99,&guard.plan)==NQ_TEX_INVALID);
    assert(NQ_TexturePlan(16,16,1,NQ_TEX_INDEX8,0)==NQ_TEX_INVALID);
    conversion_tests();
    printf("Native texture plan host PASS: %lu layouts, %lu rejected shapes/levels, bounds/canaries\n",
        (unsigned long)count,(unsigned long)rejected);
    return 0;
}
