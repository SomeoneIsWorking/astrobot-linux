# Fixes to the game's own code, appended after it by game_fixes.py (GNU as, x86-64).
# The parameter block is filled in by game_fixes.py; addresses are the relinked ones.
.intel_syntax noprefix
.text
yield:              .quad 0         # scePthreadYield's PLT stub
state:              .quad 0         # STATE, writable
gbuffer_back:       .quad 0         # draw_thread_gbuffer_prepared + 6
extra_back:         .quad 0         # draw_extra_geometry_job_kick_count + 7
geometry_back:      .quad 0         # draw_geometry_job_kick_count + 7
shadow_entry_back:  .quad 0         # draw_shadow_job_entry + 11
shadow_done_back:   .quad 0         # draw_shadow_job_done + 7

.set GBUFFER_READY, 0               # u32: Draw Extra Geometry kick count whose G-buffer prepare has finished
.set ZPREPASS_READY, 4              # u32: Draw Geometry kick count whose field prepare has finished
.set DRAW_THREAD, 8                 # the draw thread object, kept by the shadow job
.set EXTRA_GEOMETRY, 0x178          # draw thread: Draw Extra Geometry's worker
.set GEOMETRY, 0x170                # draw thread: Draw Geometry's worker
.set KICK_COUNT, 0xac               # worker: kicks so far, bumped by the draw thread before each kick
.set SPINS, 64                      # pauses between yields

gbuffer_prepared:                   # replaces `mov eax,[rbx+0x768]` at draw_thread_gbuffer_prepared; rbx = draw thread
    mov rax, [rbx+EXTRA_GEOMETRY]
    mov eax, [rax+KICK_COUNT]
    mov rdi, [rip+state]
    mov [rdi+GBUFFER_READY], eax    # a plain store is a release on x86: the prepare's stores are visible first
    mov eax, [rbx+0x768]
    jmp [rip+gbuffer_back]

extra_geometry_wait:                # replaces `mov rcx,[rax+0x178]` at draw_extra_geometry_job_kick_count; rax = draw thread
    mov rcx, [rax+EXTRA_GEOMETRY]
    mov rdi, [rip+state]
    lea rsi, [rdi+GBUFFER_READY]
    mov edx, [rcx+KICK_COUNT]
    call wait_ready
    jmp [rip+extra_back]

geometry_wait:                      # replaces `mov rax,[r14+0x170]` at draw_geometry_job_kick_count; r14 = draw thread
    mov rax, [r14+GEOMETRY]
    mov rdi, [rip+state]
    lea rsi, [rdi+ZPREPASS_READY]
    mov edx, [rax+KICK_COUNT]
    call wait_ready
    jmp [rip+geometry_back]

shadow_entry:                       # replaces `mov rax,[rdi+8]; cmp byte [rax+0xb5],0` at draw_shadow_job_entry
    mov rax, [rdi+8]
    mov rcx, [rip+state]
    mov [rcx+DRAW_THREAD], rax
    cmp byte ptr [rax+0xb5], 0
    jmp [rip+shadow_entry_back]

shadow_done:                        # replaces `mov rax,[rbx]; cmp rax,[rbp-0x10]` at draw_shadow_job_done
    mov rcx, [rip+state]
    mov rax, [rcx+DRAW_THREAD]
    mov rax, [rax+GEOMETRY]
    mov eax, [rax+KICK_COUNT]
    mov [rcx+ZPREPASS_READY], eax   # release, as above
    mov rax, [rbx]
    cmp rax, [rbp-0x10]
    jmp [rip+shadow_done_back]

wait_ready:                         # until the u32 at [rsi] is edx; keeps every register but flags
    cmp [rsi], edx                  # a plain load is an acquire on x86
    jne 1f
    ret
1:  push rbx
    push r12
    push rax
    push rcx
    push rdx
    push rsi
    push rdi
    push r8
    push r9
    push r10
    push r11                        # 16-byte aligned for the call: the sites are aligned before `call wait_ready`
    mov rbx, rsi
    mov r12d, edx
2:  mov ecx, SPINS
3:  pause
    cmp [rbx], r12d
    je 4f
    dec ecx
    jnz 3b
    call [rip+yield]
    jmp 2b
4:  pop r11
    pop r10
    pop r9
    pop r8
    pop rdi
    pop rsi
    pop rdx
    pop rcx
    pop rax
    pop r12
    pop rbx
    ret
