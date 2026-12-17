# Custom nodes

Some things can't be built from gates: a motor timer inside the chip, an encoder, or a fast algorithm that you already have in C. A *custom node* makes such a function available as an element. This chapter adds one, and shows the one number that you have to get right.

> **In this chapter:** You learn the following:
>
> - How a custom node gets from a profile to your C code.
> - How to write the function.
> - Which function numbers are safe.

<a id="call"></a>

## The way of a call

The following figure shows a node that votes: its output is on if at least two of three sensors are on.

![The board profile names the node and its number. The compiler writes a call to that number. The virtual machine passes it to ext_call in the port, which runs the C code.](figures/16-call.svg "From a profile to your code")

The profile and the firmware only share a number. The compiler checks the ports against the profile, and writes a block call with the number and the addresses. At run time, the virtual machine hands the call to your port.

<a id="describe"></a>

## Describe the node

Add the node to `custom_nodes` in the board profile:

```json
{ "type_id": "VOTE_2OO3", "function_id": 132,
  "inputs":  [ { "name": "A", "type": "bool" }, { "name": "B", "type": "bool" },
               { "name": "C", "type": "bool" } ],
  "outputs": [ { "name": "Out", "type": "bool" } ] }
```

`type_id` is the type that you use in a circuit, and the names are its ports.

> **Important:** Choose a `function_id` from 128 to 255 (`0x80` to `0xFF`). Lower numbers belong to built-in functions. If you use one, the compiler doesn't complain, and the board runs the built-in function instead of yours.

The profile for the STM32F401 in the repository has this problem. It gives its PWM generator the number 1, which is the multiplexer. A circuit with that node compiles to the following:

```output
[0000]  MUX            fn:0x01   BLK[0]       -            -> 2->1 [%IN[0] 0.0f | T_B[0]]
```

<a id="write"></a>

## Write the function

In your firmware, list the node in `g_board_custom_nodes`. The following code is the whole node:

```c
static le_status_t vote_2oo3(const uint16_t* args, int in_count, int out_count,
                             le_process_image_t* img)
{
    (void)in_count; (void)out_count;
    int on = le_process_image_get_bool(img, args[0])
           + le_process_image_get_bool(img, args[1])
           + le_process_image_get_bool(img, args[2]);
    le_process_image_set_bool(img, args[3], on >= 2);
    return LE_OK;
}

const le_custom_node_t g_board_custom_nodes[] = {
    { 0x84, "VOTE_2OO3", "2 out of 3", "Logic", "On if two of three inputs are on",
      (const le_custom_port_t[]){ { "A", LE_PORT_TYPE_BOOL, 0 }, { "B", LE_PORT_TYPE_BOOL, 0 },
                                  { "C", LE_PORT_TYPE_BOOL, 0 } }, 3,
      (const le_custom_port_t[]){ { "Out", LE_PORT_TYPE_BOOL, 0 } }, 1, vote_2oo3 },
};
const size_t g_board_custom_node_count = 1;
```

`args` holds addresses: first those of the inputs, and then those of the outputs. Read and write them through the functions of the process image, which check the ranges.

The function runs inside the scan, so follow these rules:

- Return quickly, and always in about the same time. The compiler [doesn't know](10-timing.md#budget) how long your code takes.
- Never wait for hardware. Start something in one scan, and fetch the result in a later one.
- If something fails, set a safe output. A status other than `LE_OK` ends the scan right there.

## Try it

The simulated board already has this node under the number `0x84`, next to a square root (`0x81`) and two more. The script `ch16_custom.py` describes it in a profile, compiles a circuit, and tries all eight combinations:

```output
[0000]  BLOCK          fn:0x84   BLK[0]       -            -> 3->1 [%IN[0] %IN[1] %IN[2] | T_B[0]]
[0001]  MOVE           0x00      T_B[0]       -            -> %OUT[0]
0 0 0 -> 0
0 0 1 -> 0
0 1 0 -> 0
0 1 1 -> 1
1 0 0 -> 0
1 0 1 -> 1
1 1 0 -> 1
1 1 1 -> 1
```

`BLOCK` in the listing means a call to a function outside the runtime. If you see the name of a built-in function there, your number is too low.

The optimizer never merges or removes custom nodes, because it can't know what they do. The [guide to custom nodes](../CUSTOM_NODES_GUIDE.md) has recipes for PWM, encoders, and filters.

## What to remember

- The profile describes a node for the compiler, and a table in the firmware describes it for the board. They share a number.
- The number has to be 128 or more.
- The function runs inside the scan, so it has to be short and must not wait.

Next, [Build, test, and extend](17-build-test-extend.md) looks at the repository itself.
