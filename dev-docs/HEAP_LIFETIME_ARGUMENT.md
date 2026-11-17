# Typed lifetime argument for the heap milestone

17 November 2026. This covers the delivered heap route, not typed reopening of
persisted bytes. Mapped reopening remains phase six of IMPLEMENTATION_PLAN.md.

Heap segments reserve storage through aligned operator new. Only the header
range is initialized at segment creation. Each actual allocation initializes
its own prefix, payload and required alignment gap; it does not use a cast as
a substitute for creating an arbitrary nontrivial C++ object.

The fixed-allocation prefix is established with construct_at. Its canonical
fields are live objects before access. Fresh typed payloads pass through store
ObjectLayout::construct. The default uses construct_at; records with special
lifetime requirements supply their supported layout, including MemberLayout
for noncopyable reference members. A stored pointer's uint64_t backing member
is therefore alive and appropriately aligned before atomic_ref binds to it.
Default construction of that pointer does not overwrite already-zero bytes.

For clones, store ObjectLayout::clone supplies the supported route. Trivial
copy/move payloads use the default memcpy implicit-lifetime route. For a
trivially-copyable payload with no trivial copy or move constructor, generations
explicitly constructs the destination through ObjectLayout before invoking
clone; trivially-copyable alone does not establish implicit lifetime. Other
nontrivial field layouts establish the destination and clone members lawfully.
Tests cover an immovable class with a nontrivial default constructor, and a
self-referential record cloned through MemberLayout with a stored reference.
Layouts remain responsible for their own correct construction/cloning rules.

GenerationDescriptor consists of trivially-copyable canonical fields. Fresh
descriptors are constructed before initialization. Snapshot acquisition copies
bounded bytes into an already-live local descriptor, validates its contents,
and retains decoded runtime state. It does not invoke a descriptor method on
arbitrary zero-filled bytes cast to that type. This decoder route also avoids
requiring a write to validate read-only descriptor bytes.

Persistent payload restrictions remain base StoreObject: standard layout,
trivial destruction and no stored addresses. The implementation does not place
shared_ptr, mutable leases, runtime references or space handles in segments.
Heap bookkeeping and pins are private native objects outside stored bytes.
Snapshots retain the context; segment destruction occurs only after its last
pin. Pointer/reference callers must obey the documented borrowed lifetimes.

Rewind permits reuse of private storage, expires old leases and starts fresh
objects through the same construction route on reallocation. Published payloads
are not reinitialized. All persistent payload destructors are trivial; reuse
needs no user destruction side effect. Raw aliases escaping a lease callback
remain a caller error which C++ cannot intercept.

The tests and sanitizers corroborate these paths but do not replace this
language-level account. No claim is made about opening arbitrary persisted
noncopyable objects in a fresh process or mapping. That route needs a separate
mapped fixture, byte-preservation checks and an appropriate lifetime/field
access mechanism before native persistence is accepted.
