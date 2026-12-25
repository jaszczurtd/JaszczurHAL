# RP FreeRTOS SMP hardware test

`tests/hardware/rp_freertos_smp` validates the pinned native FreeRTOS kernel on
a physical Pico or Pico 2. It verifies scheduler startup, application task
affinity on both cores, cross-core HAL mutex operation, FreeRTOS heap reporting,
and native USB CDC traffic with delayed host reads.

Build and upload through the regular native VS Code workflow:

```sh
vscode/entry/jh-vscode build \
  --project tests/hardware/rp_freertos_smp \
  --assembly pico
vscode/entry/jh-vscode upload \
  --project tests/hardware/rp_freertos_smp \
  --assembly pico \
  --port /dev/serial/by-id/<device>
```

Run the host verifier:

```sh
scripts/jh fixture verify rp_freertos_smp \
  --port /dev/serial/by-id/<device>
```

The verifier reads the status report, sends 64 KiB (`--size`) and holds off
reading for 750 ms (`--pause-ms`), so the firmware has to wait for the host.
The echo must come back intact while `app_task0` keeps advancing. Writing the
payload may take 10 s; each answer and the echo after the pause get 20 s
(`--timeout-ms`). The command exits with 1 when a check fails and with 3 when
an answer does not arrive in time; on Windows run `.\scripts\jh.ps1` with the
`COM` port.

`device_tree.json` describes the hardware of every assembly: `pico` for Pico,
`pico2-arm` and `pico2-riscv` for Pico 2. The test needs only the board. For
Pico 2 use `--assembly pico2-arm` or `--assembly pico2-riscv`. When the device
has no running CDC firmware yet, use `upload-uf2` while it is in BOOTSEL.
