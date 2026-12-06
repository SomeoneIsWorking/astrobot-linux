# TaaLite's and the camera projection's jitter over the whole render pixel, appended after the game's
# code by fsr_jitter.py (GNU as, x86-64). The parameter block is filled in by fsr_jitter.py.
.intel_syntax noprefix
.text
jitter_current:     .quad 0         # taa_jitter_current
jitter_previous:    .quad 0         # taa_jitter_previous

current:                            # called in place of taa_jitter_current; same arguments and result
    test cl, cl
    jz 1f
    jmp [rip+jitter_current]        # the clip-space form (PS5 Pro upscaler) stays the game's
1:  mov r9d, [rdi+0x36c]
    jmp jitter

previous:                           # called in place of taa_jitter_previous
    test cl, cl
    jz 1f
    jmp [rip+jitter_previous]
1:  mov r9d, [rdi+0x370]

jitter:                             # NDC: 2 (Halton(index + 1) - 0.5) * scale / render size; x lane 0, y lane 1
    vxorps xmm0, xmm0, xmm0
    vxorps xmm1, xmm1, xmm1
    cmp byte ptr [rdi+0x368], 0
    je 3f
    mov r8d, edx                    # render height; esi is the render width
    test esi, esi
    jz 2f
    mov ecx, [rdi+0x374]
    call halton
    vcvtsi2ss xmm3, xmm3, esi
    vdivss xmm0, xmm2, xmm3
    vmulss xmm0, xmm0, [rdi+0x37c]
    vaddss xmm0, xmm0, xmm0
2:  test r8d, r8d
    jz 3f
    mov ecx, [rdi+0x378]
    call halton
    vcvtsi2ss xmm3, xmm3, r8d
    vdivss xmm1, xmm2, xmm3
    vmulss xmm1, xmm1, [rdi+0x37c]
    vaddss xmm1, xmm1, xmm1
3:  vinsertps xmm0, xmm0, xmm1, 0x1c
    ret

halton:                             # xmm2 = Halton(r9d + 1, base ecx) - 0.5, summed as the game sums it
    vxorps xmm2, xmm2, xmm2
    mov eax, r9d
    test eax, eax
    js 2f
    inc eax
    mov edx, 0x3f800000
    vmovd xmm3, edx
    vcvtsi2ss xmm4, xmm4, ecx
1:  cdq
    vdivss xmm3, xmm3, xmm4
    idiv ecx
    vcvtsi2ss xmm5, xmm5, edx
    vfmadd231ss xmm2, xmm3, xmm5
    test eax, eax
    jg 1b
2:  mov edx, 0xbf000000
    vmovd xmm3, edx
    vaddss xmm2, xmm2, xmm3
    ret
