#include "pica_gbi_stream.h"
#include <cassert>
#include <cstdio>
#include <vector>
struct Command {struct {uint32_t w0;uintptr_t w1;}words;};
using Stream=PicaGbiStream<Command,6,0xb8>;
static Command command(unsigned op,uintptr_t target=0,unsigned branch=0) {
    return {{(op<<24)|(branch<<16),target}};
}
int main() {
    const auto end=command(0xb8);
    Command root[]={command(0xfc),command(6,1),command(4),command(6,3),command(0xbf),end};
    Command sub[]={command(0xf5),command(6,2,1),command(0xff),end};
    Command tail[]={command(0xe4),end,end,command(0xb1),end};
    Command broken[]={command(0x99),command(0xaa),end};
    Command *lists[]={root,sub,tail,broken};
    unsigned invalid=0;
    std::vector<unsigned> seen;
    auto resolve=[&](uintptr_t n){return n<4?lists[n]:nullptr;};
    auto execute=[&](Command *,unsigned op){
        seen.push_back(op);
        return op==0x99?0u:op==0xe4?3u:1u;
    };
    auto error=[&](Command *){invalid++;};
    Stream::run(root,resolve,execute,error);
    assert(!invalid && seen==std::vector<unsigned>({0xfc,0xf5,0xe4,0xb1,4,0x99,0xbf}));
    Command bad[]={command(6,4),command(6,0,1),end};
    lists[0]=bad+1;
    seen.clear();
    Stream::run(bad,resolve,execute,error);
    assert(invalid==2 && seen.empty());
    Command nested[Stream::max_depth+2][3]{};
    for(unsigned i=0;i<Stream::max_depth+2;i++) {
        nested[i][0]=command(6,i+1);
        nested[i][1]=command(4);
        nested[i][2]=end;
    }
    Stream::run(nested[0],[&](uintptr_t n){return nested[n];},execute,error);
    assert(invalid==3 && seen.size()==Stream::max_depth+1);
    puts("PASS GBI push, tail branch, multiword payload, failed child, invalid link and bounded nesting");
}
