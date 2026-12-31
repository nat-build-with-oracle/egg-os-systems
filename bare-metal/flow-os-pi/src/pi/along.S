// For a system that comes over the network: the card that it would otherwise find in its socket. tools/make-net-card.sh makes it, card.cpp reads it
	.data
	.balign	4096
	.globl	card_along, card_along_end
card_along:
	.incbin	"card.fat"
card_along_end:
