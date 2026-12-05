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
exempt:         .quad 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0   # material ids (binding +0x10) whose instances are kept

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
    push rsi
    push rdi
    push r11
    call exempt_instance
    pop r11
    pop rdi
    pop rsi
    test eax, eax
    jnz 5f
    lock inc qword ptr [rcx+8]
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

exempt_instance:                    # eax = 1 if any bound part of the request's model instance has an exempt material
    push rcx                        # clobbers rax, rdx, rsi, rdi, r11
    mov edx, [rip+exempt_count]
    test edx, edx
    jz 7f
    mov r11, [rbx+0x68]             # the instance's part count (r10 of the part loop)
    xor edi, edi
1:  cmp rdi, r11
    jae 7f
    mov rax, [rbx+0xc0]             # part order
    movsxd rax, dword ptr [rax+rdi*4]
    shl rax, 5
    add rax, [rbx+0x58]             # the part's entry (r9 of the part loop)
    inc rdi
    cmp qword ptr [rax], 0
    je 1b
    movsx rax, word ptr [rax+0xc]   # its binding slot
    mov rcx, [rbx+0x1a8]            # the model instance's binding table
    mov rax, [rcx+rax*8]
    test rax, rax
    je 1b
    mov rax, [rax+0x10]             # the binding's material id
    lea rcx, [rip+exempt]
    xor esi, esi
2:  cmp rax, [rcx+rsi*8]
    je 6f
    inc esi
    cmp esi, edx
    jb 2b
    jmp 1b
6:  mov eax, 1
    pop rcx
    ret
7:  xor eax, eax
    pop rcx
    ret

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
