#define VMTBUFSZ 255

#ifdef VMTRACEENABLE

    #define VMTRACE_PROLOGUE_K(CAUSE) \
        int cause_pushed = 0; \
        cause_pushed = vmtrace_pushcause(&kernelvme, (CAUSE));

    #define VMTRACE_EPILOGUE_K \
        if (cause_pushed) \
            vmtrace_popcause(&kernelvme);

    #define VMTRACE_PROLOGUE(CAUSE) \
        struct proc *vmtrace_mp = myproc(); \
        int vmtrace_cause_pushed = 0; \
        if (vmtrace_mp) \
            vmtrace_cause_pushed = vmtrace_pushcause(&vmtrace_mp->current_event, (CAUSE));

    #define VMTRACE_EPILOGUE \
        if (vmtrace_cause_pushed) \
            vmtrace_popcause(&vmtrace_mp->current_event);

    #define VMTRACE_EPILOGUE_ERR \
        if (vmtrace_cause_pushed) \
            vmtrace_popcause(&vmtrace_mp->current_event); \
        if (vmtrace_mp) \
            vmtrace_mp->current_event.error = 1;

#else

    // When VMTRACEENABLE is disabled, the macros expand to nothing.
    #define VMTRACE_PROLOGUE_K
    #define VMTRACE_EPILOGUE_K
    #define VMTRACE_PROLOGUE
    #define VMTRACE_EPILOGUE
    #define VMTRACE_EPILOGUE_ERR

#endif


int         vmtrace_isbufempty(void);
int         vmtrace_pushevent(struct vm_event* e);
int         vmtrace_popevent(struct vm_event* e);
// void        vmtrace_alloc(int pid, uint64 start, uint64 end, uint8 cause, int wkup);
// void        vmtrace_dealloc(int pid, uint64 start, uint64 end, uint8 cause, int wkup);
void        vmtrace_printeventk(struct vm_event* e);
int         vmtrace_pushcause(struct vm_event* e, uint8 cause);
uint8       vmtrace_popcause(struct vm_event* e);
uint8       vmtrace_peekcause(struct vm_event* e);
int         vmtrace_causestackempty(struct vm_event* e);
int         vmtrace_causestackcontains(struct vm_event *e, uint8 cause);
void        vmtrace_vmeinit(struct vm_event *e, uint64 range_start, uint64 range_end);
void        vmtrace_mergeorsend(uint64 new_range_start, uint64 new_range_end);
int         vmtrace_genid();