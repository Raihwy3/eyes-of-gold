#ifndef EOG_PICA_GBI_STREAM_H
#define EOG_PICA_GBI_STREAM_H
#include <cstdint>

// The decoder owns control flow. Geometry and state handlers consume one
// command, a complete multiword command, or a bounded span of triangles.
// A rejected command ends just its list, preserving the caller's continuation.
template<class Command,unsigned Call,unsigned End>
struct PicaGbiStream {
    static constexpr unsigned max_depth=64;
    template<class Resolve,class Execute,class Error>
    static void run(Command *cmd,Resolve resolve,Execute execute,Error error) {
        Command *resume[max_depth];
        unsigned depth=0;
        while(cmd) {
            uint32_t first=cmd->words.w0;
            unsigned op=first>>24;
            if(op==Call) {
                Command *next=resolve(cmd->words.w1);
                bool branch=(first>>16)&1;
                if(!next || next==cmd || (!branch && depth==max_depth)) {
                    error(cmd);
                    if(!branch){++cmd;continue;}
                }else {
                    if(!branch)resume[depth++]=cmd+1;
                    cmd=next;
                    continue;
                }
            }else if(op!=End) {
                unsigned words=execute(cmd,op);
                if(words){cmd+=words;continue;}
            }
            if(!depth)return;
            cmd=resume[--depth];
        }
    }
};
#endif
