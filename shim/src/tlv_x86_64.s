# libsnow TLV thunks. The compiler calls a TLV thunk with the descriptor in %rdi and expects
# the address in %rax with every other register preserved (including %rdi and the XMM regs).

	.text
	.globl	_snow_tlv_get_addr
	.globl	__tlv_bootstrap
	.p2align	4
_snow_tlv_get_addr:
	pushq	%rdi
	pushq	%rsi
	pushq	%rdx
	pushq	%rcx
	pushq	%r8
	pushq	%r9
	pushq	%r10
	pushq	%r11
	subq	$8, %rsp            # 16-byte align for the call
	movq	8(%rdi), %rdi       # key
	callq	_pthread_getspecific
	addq	$8, %rsp
	popq	%r11
	popq	%r10
	popq	%r9
	popq	%r8
	popq	%rcx
	popq	%rdx
	popq	%rsi
	popq	%rdi
	testq	%rax, %rax
	je	Lslow
	addq	16(%rdi), %rax
	retq

	.p2align	4
__tlv_bootstrap:
Lslow:
	pushq	%rbp
	movq	%rsp, %rbp
	pushq	%rdi                # -8(%rbp)
	pushq	%rsi
	pushq	%rdx
	pushq	%rcx
	pushq	%r8
	pushq	%r9
	pushq	%r10
	pushq	%r11                # -64(%rbp)
	subq	$512, %rsp
	andq	$-64, %rsp
	fxsave64	(%rsp)
	movq	-8(%rbp), %rdi
	callq	_snow_tlv_slow_c
	fxrstor64	(%rsp)
	leaq	-64(%rbp), %rsp
	popq	%r11
	popq	%r10
	popq	%r9
	popq	%r8
	popq	%rcx
	popq	%rdx
	popq	%rsi
	popq	%rdi
	popq	%rbp
	retq
