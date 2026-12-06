# Model instance thinning in display_list_build, appended after the game's code by model_thinning.py
# (GNU as, x86-64). The parameter block is filled in by model_thinning.py.
.intel_syntax noprefix
.include "instance_hash.inc"
.text
next_instance:  .quad 0             # display_list_build_next_instance
no_cull:        .quad 0             # display_list_build_no_cull
cull_tests:     .quad 0             # display_list_build_cull_tests
model_count:    .long 0
                .long 0
models:         .fill 8 * 48, 1, 0  # per model: keep below this hash (of 65536), name length, name bytes (40)

cull:                               # replaces `xor r15d,r15d; test r14b,r14b; je no_cull` at display_list_build_cull
    push rax
    push rcx
    push rdx
    push rsi
    push rdi
    mov rsi, [rbx+0xd8]             # the request's model instance
    mov rsi, [rsi]                  # its model resource
    mov rsi, [rsi+0x10]             # the resource's name
    lea rdi, [rip+models]
    mov ecx, [rip+model_count]
1:  test ecx, ecx
    jz 5f
    xor eax, eax
2:  cmp eax, [rdi+4]                # a match of the name's first `length` bytes
    jae 4f
    mov dl, [rsi+rax]
    cmp dl, [rdi+8+rax]
    jne 3f
    inc eax
    jmp 2b
3:  add rdi, 48
    dec ecx
    jmp 1b
4:  mov rax, [rbx+0xd8]
    instance_hash
    cmp eax, [rdi]
    jb 5f
    pop rdi
    pop rsi
    pop rdx
    pop rcx
    pop rax
    xor r15d, r15d
    jmp [rip+next_instance]
5:  pop rdi
    pop rsi
    pop rdx
    pop rcx
    pop rax
    xor r15d, r15d
    test r14b, r14b
    jne 6f
    jmp [rip+no_cull]
6:  jmp [rip+cull_tests]
