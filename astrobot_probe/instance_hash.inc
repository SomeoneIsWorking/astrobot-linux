# A model instance's thinning hash, shared by the appended display_list_build hooks (GNU as, x86-64).
.macro instance_hash                # eax: hash of the instance pointer in rax, 16 bits; clobbers edx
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
.endm
