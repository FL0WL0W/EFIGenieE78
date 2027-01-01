# Interpreted tunes on E78

Rebuild and burn saved tunes with the matching editor. The firmware rejects older binary formats and incompatible instruction layouts. The example builder in [E78IntegrationTests.cpp](tests/E78IntegrationTests.cpp) emits host-native bytes for host tests. An E78 encoder must use big-endian words and floats.

## Wire format

Instruction lengths count four-byte words. Other lengths count bytes. Every instruction starts on a four-byte boundary. The engine consumes these fields in order.

| Field | Encoding |
| --- | --- |
| Processor | Eight bytes in fixed order. The target and every scalar layout must match before reading a word. |
| Format | A uint32 with marker 0x45, version 5, index bits and size bits in descending byte order. E78 uses `0x45050c14`. |
| Length | A uint32 counting bytes from the variable count through the final root, excluding the CRC |
| Variable count | A uint32 giving the highest available one-based variable ID |
| Operation count | A uint32 giving the number of distinct operation IDs |
| Operation IDs | One uint32 per distinct operation ID in order of first use, including nested operations |
| Phases | A uint32 with two bits per root, least significant pair first. Startup is 1, loop is 2, both is 3. |
| Roots | One instruction per active phase pair, in order |
| CRC | CRC32 over the processor definition through the final root |
| Variable metadata | uint32 compressed size, gzip declaration text, then a CRC32 over this size word and compressed data |

The first byte is `EF` in hex. The second identifies the target (1 E78,
2 Purple Pill W806, 3 ESP32C6 Expander, 0 unassigned). Bytes 2 through 7
hold two nibbles each, high nibble first, in VariableType order from UINT8 to
BOOLEAN. The final nibble is reserved and zero. Bit 3 selects big-endian
for multibyte types. The other bits store log2 of the byte alignment.
The E78 prefix is `EF 01 09 AB 09 AB AB 00`. Format begins at byte 8,
Length at byte 12, and variable metadata at byte `20 + Length`.

The engine and expander use the same operation registry for a given set of
board services. Rebuild tunes using the matching version 5 editor and firmware.
The engine template uses phase mask 0x27. Its sync latch lives in the program.

On E78 each instruction starts with one uint32. The upper 12 bits give a zero-based index into the ID table. The lower 20 bits count four-byte words including the header, payload, children and final padding. For example, `0x00100002` selects the second operation ID and spans eight bytes. A tune can reference 4,096 distinct IDs, each as often as needed. A group can encode up to 4,194,300 bytes including its children. The E78 config block limits the full tune to 128 KiB. The original header address remains the stable instance key.

The editor accepts an optional entry in the board's `ProcessorDefinition` array. Omitting it selects the E78 defaults shown below.

```js
{ type: 'Instruction', indexBits: 12, sizeBits: 20 }
```

Both widths must be positive integers totaling 32 or 64. A 64-bit header occupies two four-byte words. The editor uses the matching unsigned integer byte order from the board definition. Each firmware build must support the chosen layout. The E78 interpreter uses compile-time masks and shifts for 12/20 only.

| ID | Payload |
| --- | --- |
| 10000 | A uint32 slot count, that many uint32 variable IDs in frame order, then one complete child instruction. |
| 10001 | A uint32 count of direct children followed by that many complete instructions. |
| 10023 | One child. The first argument is the condition and all remaining arguments are passed to the child. |
| 20012 | A float sampling period in seconds, uint16 record length, two padding bytes and a child with one result slot. |
| 20014 | A float interval in seconds and one child receiving the current arguments. |
| 20015 | A CAN identifier and a child receiving a CAN frame. |
| 20033 | A uint32 communication service ID, then the listen and transmit CAN identifiers (one CANIdentifier_t each). |
| 40002 | A child receiving an output level. |
| 40006 | A nonzero uint32 count, that many strictly increasing float TDC angles in [0, 720), then one output child per physical coil. |
| 40007 | A float TDC, uint8 injection position mode, three padding bytes and a child receiving an output level. |
| 40009 | A uint32 PID responder ID, an 8-bit OBD-II PID, three padding bytes and a child returning one value without parameters. |
| 40010 | A uint32 DID responder ID, a 16-bit UDS DID, two padding bytes and a child returning one value without parameters. |
| 40011 | A uint32 OBD-II PID responder ID followed by a uint32 communication service ID. |
| 40012 | A uint32 UDS DID responder ID followed by a uint32 communication service ID. |

Every group stores a four-byte child count. An empty group occupies eight bytes on E78. A package around Add with one forwarded input occupies 24 bytes. Its words are the package header, `3`, the three IDs, and the Add header.

ID zero in a package consumes the next caller slot, including for outputs. Positive IDs address the contiguous VariableMap. Groups pass the same frame to each child. Instructions may have at most 255 slots and a path may include up to 16 instructions including its root. These bounds limit temporary stack usage. The loader checks structure, registered operation IDs, input and output positions, and variable ID ranges. The encoder remains responsible for compatible variable types, hardware routing and meaningful calibration values.

Leaf payloads use the registered operation's Config layout. Pad short fields explicitly and zero reserved bytes. Align numeric fields from the start of the tune, including its length word, using the target processor's type alignment. Store the tune at an address that meets the strictest alignment it uses. On E78, double, int64 and uint64 require eight-byte alignment. The following cases use trailing data.

* A constant starts with a one-byte VariableType and three padding bytes, followed by its value. BIGOTHER uses a uint32 length and that many raw bytes. OTHER uses eight bytes.
* A lookup table starts with X resolution, table type and two reserved bytes. A two-axis table starts with X resolution, Y resolution, table type and one reserved byte. Float axes follow in X then Y order. Each axis must be nondecreasing. Binary search selects the first matching breakpoint for an exact match. Values follow at their natural alignment with X varying fastest.
* A polynomial stores float minimum and maximum, uint8 coefficient count, three padding bytes and the coefficients in ascending power order. The count includes the constant. The FIR filter stores float sample period, uint16 order, two reserved bytes and that many float coefficients.
* CAN pack begins with eight base bytes in frame order. Both pack and parse then have a uint8 field count, three padding bytes and that many Field records. Use the target ABI for CAN identifier and flag bitfields.
* Universal 1x has a one-byte edge mode, three reserved bytes and a float position. BothEdges stores rising then falling positions.

## Adding an operation

Declare the calibration layout beside the operation. The binder infers the layout from a public `_config` reference. An operation that only uses its arguments can omit this member.

```cpp
struct LowPassConfig
{
    float Alpha;

    bool Validate() const { return Alpha >= 0 && Alpha <= 1; }
};

struct LowPass
{
    const LowPassConfig &_config;
    float Previous = 0;

    float Execute(float x)
    {
        Previous += _config.Alpha * (x - Previous);
        return Previous;
    }
};
```

Register with `Bind<LowPass>(id)` in ascending ID order. The adapter infers `OperationSignature{returns, parameters}` from `Execute`. A void return adds zero outputs and a tuple adds one per element. For direct tests, construct `LowPass filter{config}` and keep the config alive for the lifetime of the filter. Generic code can use `Binding::Config<Op>` to get the type of the calibration.

An operation that only needs setup can define `Initialize()` and omit `Execute()`. Its signature is `{0, 0}`. Returning false from `Initialize()` aborts startup.

The binder uses `std::is_empty_v<Op>` for plain operations. For configured operations it checks whether the operation is larger than one pointer. Adding `Previous` makes `LowPass` persistent. An operation containing only the config reference, such as the FIR filter, runs as a temporary. Extra alignment can also increase the size. An operation with a custom `Create` factory always gets a persistent instance.

The compile-time registries are in `OperationRegistry.h`, `EmbeddedIOOperationRegistry.h`, `ReluctorOperationRegistry.h` and `EFIGenieOperationRegistry.h`. Use `Operation` for a validated instruction inside a loaded tune.

## Diagnostic operations

Put the setup instructions in the engine’s pre-sync group or the expander’s main group. Use the following order.

1. Select a platform communication service or use `Operation_CreateISOTPService` (20033) to register a CAN transport. E78 keeps its built-in UDS channel private. To use the same CAN pair, explicitly request listen ID `0x7E0` and transmit ID `0x7E8` on the same bus. CANService reuses the existing channel.
2. Create a PID responder (40011), a DID responder (40012), or both. Each selects its communication service by ID. Use one responder per protocol on each transport. The first matching callback consumes the request.
3. Register readers with 40009 or 40010, choosing the responder by ID. Each map stores a one-pointer `Operation<Owner>` per diagnostic identifier.

The registry keys services by interface and 32-bit ID. A PID responder, a DID responder and a transport can all use ID 1. Duplicate keys and missing dependencies fail startup. The registry stays available while the tune runs. On stop or failed startup, the runtime drops queued diagnostics, destroys tune-created responders and removes tune registrations. CANService retains its cached transports.

A board can publish a communication service before startup with `Services::Registry->RegisterPlatform<ICommunicationService>(id, service)`. The platform supplies the lifetime and framing. `Services::Registry->ForEachPlatform<ICommunicationService>(visit)` visits the platform IDs, including between tunes. E78 pre-registers no communication services.

A diagnostic child must have signature `{1, 0}`. For example, a package around Multiply with IDs `{0, 12, 13}` reads variables 12 and 13 and returns their product to the requester. The tune must produce the correct scalar width or byte array for the identifier. The responder serializes scalars in network byte order, preserves array order and rejects empty results and pointers. Tune-created responders share a four-request queue. The engine or expander processes one request per loop in the foreground.

Direct C++ callers can pass a successfully loaded `Root` to `RegisterPID` or `RegisterDID`. Use the responder’s interpreter to load the root, and remove the registration before clearing that interpreter. The root signature is checked only at registration.

## Binding board services

E78 binds its timer, digital, analog and CAN interfaces when compiling the registry. Each operation declares only the services it uses. For example, a tick reader can be an empty class.

```cpp
template<EmbeddedIOServices::ITimerService *const &TimerService>
struct Operation_GetTick
{
    EmbeddedIOServices::tick_t Execute() { return TimerService->GetTick(); }
};
```

Declare each pointer with static storage and a constant address. C++17 allows the template to refer to the named pointer even when the service is a base interface of a board member. In [main.cpp](src/main.cpp), the board has function-local static storage so construction still happens when execution reaches its declaration.

```cpp
static constexpr ITimerService *timerService = &system.TimerService;
static constexpr IDigitalService *digitalService = &system.DigitalService;
static constexpr IAnalogService *analogService = &system.AnalogService;
static constexpr ICANService *canService = &MPC5xxx::MPC5xxxFlexCAN2Service::Instance();
static OperationArchitecture::Interpreter interpreter;
using Services = EmbeddedIOOperationServices<&interpreter, timerService, digitalService, analogService, canService>;
```

List each operation and its service pointers in template parameter order.

```cpp
return MakeOperations(
    Bind<Operation_AnalogPinRead, Services::AnalogService>(20001),
    Bind<Operation_DigitalPinInterruptRecord, Services::DigitalService, Services::TimerService>(20003),
    Bind<Operation_FIRFilter<float>>(20013),
    Bind<Operation_Interval, Services::TimerService, Services::Interpreter>(20014)
);
```

`Bind` only instantiates the operation when every service pointer is non-null. An omitted trailing service defaults to `NoService<Interface>`. `MakeOperations` excludes unavailable operations at compile time and preserves ID order. E78 omits PWM, so a tune containing a PWM instruction fails validation before pin setup. Changing board service bindings requires a firmware rebuild.

## Validation and hardware setup

`Execute` is the only required method for an ordinary typed operation. The binder detects the other lifecycle methods at compile time.

1. Put field checks in `bool Validate() const` on the config. For trailing arrays or embedded instructions, use `bool Validate(size_t size) const`. The size includes payload padding and excludes the enclosing instruction header. Check lengths before reading arrays. For embedded instructions, declare the config as `template<const Interpreter *Owner>` and use `const MyConfig<Owner> &_config` on the operation. Validate each child in storage order and verify where it ends. A recorder calls `SampleOperation().Validate({1, 0})` to require one output and no inputs.
2. Compute dynamic signatures in `OperationSignature() const` on the operation. Signature queries can use a temporary operation before construction, so keep them independent of runtime state and hardware. Keep constructors free of hardware setup.
3. After all persistent instances have been created, the loader calls `bool Validate() const` on operations that define it. This method can inspect constructed state and query services. For example, a recorder checks its allocated frames and timer range here. Stateless operations receive temporary instances.
4. Only after both passes succeed, use `void Initialize()` for setup or `bool Initialize()` when setup can fail. Each parent initializes its children once in storage order. Keep any state needed by callbacks in a persistent operation.
5. Release acquired resources in the destructor. Handle temporary operations and instances whose initializer failed or never ran.

## Groups, conditions and packages

`CoreOperations<Variables, Services::Interpreter>` registers package, group and condition alongside the arithmetic and table operations. Only `Operation_Package` uses the variable map. Bind the same map that the tune initializes before calling `Interpreter::Load`.

Group reads a 32-bit count from its config. Each nested group counts as one child. Validation checks that the indicated children fill the payload exactly. Condition reads the child header directly from its payload and checks that exactly one child fills it.

Package reads `Count` from its fixed config and the IDs immediately after it. The first validation pass checks that the count fits, that the child fills the rest of the package, and that the number of IDs matches the child signature. The second pass checks IDs against the variable map.

Group children must agree on the direction of each shared argument. The longest compatible child determines the group signature. An empty group has signature `{0, 0}`.

Typed operations need no signature declaration. Raw operations use `void Execute(Variable **args)` and either declare a fixed signature such as `static constexpr OperationSignature Signature{1, 2};` or compute `OperationArchitecture::OperationSignature OperationSignature() const` after configuration validation.

Returns normally precede inputs. A condition prepends its Boolean input, so a conditional Add has the frame `[condition, result, left, right]` and the signature `{1, 3, 1}`. The third field, `FirstReturn`, lets a package distinguish the result from the condition. Binding the condition to a variable removes that leading input. A package with IDs `{1, 0, 2, 3}` therefore exposes only one return. These signatures exist during validation and add no fields to instructions or operation instances.

## Ownership and lifecycle

Give each concurrently active tune its own interpreter and variable map. The first argument of `EmbeddedIOOperationServices` binds the interpreter used by both the tune and its child operations. Load the registry on that same interpreter. Keep the tune image and its interpreter alive through `Stop()`.

`Operation<Owner>` stores only the instruction address. The interpreter is bound at compile time. Specify output types in the template arguments and pass inputs as ordinary arguments.

```cpp
mainLoop.Execute();
bridge.Execute(-0.25f, true);
bool synced = sync.Execute<bool>();
float sum = add.Execute<float>(uint8_t{1}, 3.5f);
auto [frequency, duty] = capture.Execute<float, float>();
```

Multiple outputs return a tuple. You can also write `capture.Execute<std::tuple<float, float>>()`. In a dependent template context C++ requires the spelling `_sync.template Execute<bool>()`.

The typed call builds a temporary frame with outputs first, followed by inputs. Match the slot count and layout validated at load time. Use `Execute(frame)` with a `Variable **` for custom layouts, shared slots or inputs that the operation modifies in place.

A config accessor locates the child within the instruction. For example, ignition calls `_config.Output().Execute(true)`. The injector prime config starts with its child's instruction header. Keep the config and its child together for the lifetime of the instance.

The interpreter validates the tune, records instruction boundaries and counts persistent instances. It then allocates a sorted array of instruction and instance pointers, constructs the persistent operations, validates operations in storage order and initializes the roots. A failure discards the tune and releases owned resources. Hardware writes already made by an initializer may persist. On MPC5566 the row costs eight bytes, plus the operation and allocator overhead. Ordinary stateless operations, packages, groups and conditions have no entry.

At load time the interpreter resolves the ID table against the sorted registry in flash, rejects duplicates and unsupported IDs, and validates each instruction index. The RAM dispatch array contains one function pointer per ID in tune order, costing four bytes per distinct ID on MPC5566. Execution indexes the array directly. Validation, initialization and teardown can still use the original IDs in flash. The separate instance lookup keeps its cursor and binary search fallback.

Each interpreter shares one lock-free atomic cursor across foreground and callback executions. It hints at the next instance row. Each lookup reads the hint once, checks the adjacent keys, and searches only the earlier or later rows if needed. An interrupt can change which lookup is fast without changing which instance is selected. The cursor does not synchronize operation state or variable access. Stop all readers before changing the instance array.

Keep the tune bytes unchanged while the interpreter is running. Load the updated tune to change its calibration or operations.

Stop the running tune before writing flash. The E78 foreground loop handles queued editor requests between walks. Shutdown requires a running timer interrupt so queued task cancellations can complete. Hardware timing and repeated burns still need bench verification.

## Host verification

[InterpreterTests.cpp](libs/OperationArchitecture/test/src/InterpreterTests.cpp) exercises the interpreter in the OperationArchitecture unit suite. The E78 integration target covers whole tunes, engine restarts, the expander and sharing ISO-TP with E78’s UDS handler. Run it from the E78 root with the local repositories populated.

```sh
cmake -S tests -B build/interpreter-host-tests
cmake --build build/interpreter-host-tests --parallel
ctest --test-dir build/interpreter-host-tests --output-on-failure
```
