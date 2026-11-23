/* Microsoft C 64-bit integer helpers that NT 3.1 - 3.51 kernels do not export.
 * Stack-argument helpers pop their operands (16 bytes); the shift helpers take
 * the value in EDX:EAX and the count in CL. */
        .text
        .globl _whAllmul, _whAlldiv, _whAulldiv, _whAllrem, _whAullrem
        .globl _whAllshl, _whAllshr, _whAullshr, _whAlldvrm, _whAulldvrm

_whAllmul:
        movl    8(%esp), %eax
        movl    16(%esp), %ecx
        orl     %eax, %ecx
        movl    12(%esp), %ecx
        jnz     1f
        movl    4(%esp), %eax
        mull    %ecx
        ret     $16
1:      pushl   %ebx
        mull    %ecx                    /* a.hi * b.lo */
        movl    %eax, %ebx
        movl    8(%esp), %eax
        mull    20(%esp)                /* a.lo * b.hi */
        addl    %eax, %ebx
        movl    8(%esp), %eax
        mull    %ecx                    /* a.lo * b.lo */
        addl    %ebx, %edx
        popl    %ebx
        ret     $16

/* The division helpers call the C routines in hmathc.c (cdecl, 64-bit args). */
        .macro DIVHELPER name, routine
\name:
        pushl   16(%esp)
        pushl   16(%esp)
        pushl   16(%esp)
        pushl   16(%esp)
        call    \routine
        addl    $16, %esp
        ret     $16
        .endm

        DIVHELPER _whAlldiv, _WhSignedDiv
        DIVHELPER _whAulldiv, _WhUnsignedDiv
        DIVHELPER _whAllrem, _WhSignedRem
        DIVHELPER _whAullrem, _WhUnsignedRem

/* Quotient in EDX:EAX, remainder in EBX:ECX. */
_whAlldvrm:
        subl    $8, %esp
        pushl   %esp                    /* remainder output */
        pushl   28(%esp)
        pushl   28(%esp)
        pushl   28(%esp)
        pushl   28(%esp)
        call    _WhSignedDivRem
        addl    $20, %esp
        movl    (%esp), %ecx
        movl    4(%esp), %ebx
        addl    $8, %esp
        ret     $16

_whAulldvrm:
        subl    $8, %esp
        pushl   %esp
        pushl   28(%esp)
        pushl   28(%esp)
        pushl   28(%esp)
        pushl   28(%esp)
        call    _WhUnsignedDivRem
        addl    $20, %esp
        movl    (%esp), %ecx
        movl    4(%esp), %ebx
        addl    $8, %esp
        ret     $16

_whAllshl:
        cmpb    $64, %cl
        jae     2f
        cmpb    $32, %cl
        jae     1f
        shldl   %cl, %eax, %edx
        shll    %cl, %eax
        ret
1:      movl    %eax, %edx
        xorl    %eax, %eax
        andb    $31, %cl
        shll    %cl, %edx
        ret
2:      xorl    %eax, %eax
        xorl    %edx, %edx
        ret

_whAllshr:
        cmpb    $64, %cl
        jae     2f
        cmpb    $32, %cl
        jae     1f
        shrdl   %cl, %edx, %eax
        sarl    %cl, %edx
        ret
1:      movl    %edx, %eax
        sarl    $31, %edx
        andb    $31, %cl
        sarl    %cl, %eax
        ret
2:      sarl    $31, %edx
        movl    %edx, %eax
        ret

_whAullshr:
        cmpb    $64, %cl
        jae     2f
        cmpb    $32, %cl
        jae     1f
        shrdl   %cl, %edx, %eax
        shrl    %cl, %edx
        ret
1:      movl    %edx, %eax
        xorl    %edx, %edx
        andb    $31, %cl
        shrl    %cl, %eax
        ret
2:      xorl    %eax, %eax
        xorl    %edx, %edx
        ret
