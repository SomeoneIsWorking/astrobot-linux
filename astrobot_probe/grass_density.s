# Grass thinning and counting in display_list_build, appended after the game's code by grass_density.py
# (GNU as, x86-64). The parameter block is filled in by grass_density.py.
.intel_syntax noprefix
.text
part_filter:    .quad 0             # display_list_build_part_filter: the part has a binding
part_unbound:   .quad 0             # display_list_build_part_unbound
part_rejected:  .quad 0             # display_list_build_part_rejected: the part is left out
append_next:    .quad 0             # display_list_build_append_next
ret_build:      .quad 0             # return address of display_list_build_named's call
ret_named:      .quad 0             # return address of pass_job_list_build's call
counters:       .quad 0             # per pass, 32 bytes: parts listed, dropped, kept as exempt (u64)
threshold:      .long 0             # keep a part whose model instance hashes below this (of 65536)
pass_count:     .long 0
exempt_count:   .long 0
                .long 0
hashes:         .long 0, 0, 0, 0, 0, 0, 0, 0   # FNV-1a of each thinned bucket, in counter order
exempt:         .quad 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0   # material ids (binding +0x10) kept

part:                               # replaces `mov r14,[rcx+rax*8]; test r14,r14; je part_unbound` at display_list_build_part_binding
    mov r14, [rcx+rax*8]            # the part's material binding
    test r14, r14
    jne 1f
    jmp [rip+part_unbound]
1:  push rax
    push rcx
    push rdx
    call grass_pass
    test ecx, ecx
    js 4f
    mov rax, [rbx+0xd8]             # the request's model instance
    shr rax, 4
    imul eax, eax, 0x9e3779b1
    mov edx, eax
    shr edx, 15
    xor eax, edx
    imul eax, eax, 0x2c1b3c6d
    mov edx, eax
    shr edx, 13
    xor eax, edx
    shr eax, 16
    cmp eax, [rip+threshold]
    jb 4f
    shl ecx, 5
    add rcx, [rip+counters]
    mov rax, [r14+0x10]             # the binding's material id
    xor edx, edx
    cmp edx, [rip+exempt_count]
    jae 3f
2:  push rcx
    lea rcx, [rip+exempt]
    cmp rax, [rcx+rdx*8]
    pop rcx
    je 5f
    inc edx
    cmp edx, [rip+exempt_count]
    jb 2b
3:  lock inc qword ptr [rcx+8]
    pop rdx
    pop rcx
    pop rax
    mov r10, [rbx+0x68]             # as the game leaves them when its own filter rejects a binding
    mov r9, [rbx+0x58]
    mov r8, [rbx+0x18]
    mov sil, 1
    jmp [rip+part_rejected]
5:  lock inc qword ptr [rcx+16]
4:  pop rdx
    pop rcx
    pop rax
    jmp [rip+part_filter]

append:                             # replaces `inc dword [rsi+0x68]; add qword [rbx+0x30],0x18` at display_list_build_append_count
    inc dword ptr [rsi+0x68]
    add qword ptr [rbx+0x30], 0x18
    push rax
    push rcx
    push rdx
    call grass_pass
    test ecx, ecx
    js 1f
    shl ecx, 5
    add rcx, [rip+counters]
    lock inc qword ptr [rcx]
1:  pop rdx
    pop rcx
    pop rax
    jmp [rip+append_next]

grass_pass:                         # ecx: counter index of the bucket this build fills, or -1; clobbers rax, rdx
    mov ecx, -1
    mov rax, [rbp+8]                # display_list_build's frame: called from display_list_build_named
    cmp rax, [rip+ret_build]
    jne 9f
    mov rdx, [rbp]
    mov rax, [rdx+8]                # which pass_job_list_build called
    cmp rax, [rip+ret_named]
    jne 9f
    mov rdx, [rdx]
    mov eax, [rdx-0xa0]             # pass_job_list_build's bucket hash
    xor ecx, ecx
    cmp ecx, [rip+pass_count]
    jae 8f
    lea rdx, [rip+hashes]
1:  cmp eax, [rdx+rcx*4]
    je 9f
    inc ecx
    cmp ecx, [rip+pass_count]
    jb 1b
8:  mov ecx, -1
9:  ret
