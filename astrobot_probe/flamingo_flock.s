# Flamingo flock thinning in display_list_build, appended after the game's code by flamingo_flock.py
# (GNU as, x86-64). The parameter block is filled in by flamingo_flock.py.
.intel_syntax noprefix
.include "instance_hash.inc"
.text
next_instance:  .quad 0             # display_list_build_next_instance
no_cull:        .quad 0             # display_list_build_no_cull
cull_tests:     .quad 0             # display_list_build_cull_tests
threshold:      .long 0             # keep an instance that hashes below this (of 65536)
                .long 0
model:          .quad 0, 0, 0, 0    # the thinned model's resource name, NUL-terminated

cull:                               # replaces `xor r15d,r15d; test r14b,r14b; je no_cull` at display_list_build_cull
    push rax
    push rcx
    push rdx
    mov rax, [rbx+0xd8]             # the request's model instance
    mov rax, [rax]                  # its model resource
    mov rax, [rax+0x10]             # the resource's name
    lea rcx, [rip+model]
1:  mov dl, [rax]
    cmp dl, [rcx]
    jne 3f
    inc rax
    inc rcx
    test dl, dl
    jnz 1b
    mov rax, [rbx+0xd8]
    instance_hash
    cmp eax, [rip+threshold]
    jb 3f
    pop rdx
    pop rcx
    pop rax
    xor r15d, r15d
    jmp [rip+next_instance]
3:  pop rdx
    pop rcx
    pop rax
    xor r15d, r15d
    test r14b, r14b
    jne 4f
    jmp [rip+no_cull]
4:  jmp [rip+cull_tests]
