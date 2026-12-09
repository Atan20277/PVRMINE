# สรุปผลตรวจ log จริง (BXM-8-256)

อ้างอิงจาก log ใน `/storage/emulated/0/Download/pvrmine_logs` — 5 ไฟล์ JSONL,
20,575 events, เซสชันเกมยาว ~90 วินาที (20,119 events)

## ผลที่วัดได้

| รายการ | ค่า |
|---|---|
| `vkGetPhysicalDeviceImageFormatProperties2` ที่ล้มเหลว | **0** |
| format ที่ DXVK ขอแล้ว driver ไม่รองรับ | **0** |
| SPIR-V capability ที่ device ไม่มี | **0** |
| จำนวน shader module ที่ไม่ซ้ำ | 228 |
| images / shaders / barriers / submits / presents | 1054 / 228 / 1498 / 8397 / 875 |
| เฟรมเรตในเซสชันยาว | ~10.8 fps (80.6 วินาที) |

**ข้อสรุปสำคัญ: จอเขียวไม่ใช่เพราะ `VkFormat` ไม่รองรับ** เพราะไม่มี query ใด
ล้มเหลวเลย

## format ที่เกมใช้จริง

- `VK_FORMAT_122` = `VK_FORMAT_B10G11R11_UFLOAT_PACK32` — HDR render target 27 รูป
- `VK_FORMAT_1000156003` = `VK_FORMAT_G8_B8R8_2PLANE_420_UNORM` — NV12 วิดีโอ
  94 รูป ขนาด 1920x1080, ใช้ `MUTABLE_FORMAT | EXTENDED_USAGE`,
  `TRANSFER_SRC | TRANSFER_DST | SAMPLED`
- swapchain: `VK_FORMAT_B8G8R8A8_UNORM` + `SRGB_NONLINEAR`, ส่วนใหญ่เป็น
  `IMMEDIATE` (มี `FIFO` หนึ่งครั้ง), 1280x720 และ 800x600

## สาเหตุจอเขียว/สีเพี้ยนที่เป็นไปได้ (เรียงตามความน่าจะเป็น)

1. **NV12 / YCbCr conversion** — ถ้า sampler ไม่ได้ทำ YCbCr conversion หรือใช้
   plane/chroma location ผิด จะได้ภาพเขียว/ม่วงแบบนี้ M1 เพิ่มการเก็บ
   `VK_FORMAT_FEATURE_SAMPLED_IMAGE_YCBCR_CONVERSION_*` ของ NV12 ลง baseline
   เพื่อยืนยันบนเครื่องจริง
2. **present path** — `B8G8R8A8_UNORM` + `SRGB_NONLINEAR` + `IMMEDIATE`
   เป็นจุดที่ wrapper/compositor สลับ channel หรือทำ gamma ซ้ำได้ง่าย
   ทดลองด้วย `PVRMINE_PRESENT_MODE=fifo`
3. **HDR target** — `B10G11R11_UFLOAT_PACK32` ถ้า decode ผิดจะสีเพี้ยน
   แต่ปกติไม่ทำให้เป็นสีเขียวทึบทั้งจอ

Vulkan layer ไม่สามารถแก้ compositor ที่สลับ BGRA/RGBA ได้ M1 จึงแก้เฉพาะ
ค่าที่ driver รายงานผิด และเพิ่มสวิตช์ present mode ให้ทดสอบสมมติฐาน

## extension ที่ขาด

driver โฆษณา 140 device extensions แต่ขาด:

- `VK_EXT_memory_budget` — DXVK ใช้ query งบหน่วยความจำ; M1 synthesize ให้
  (เป็น query-only ไม่มี device feature จึงปลอมได้อย่างปลอดภัย)
- `VK_EXT_memory_priority` — **ไม่อ้าง** เพราะมี device feature จริง
  การอ้างโดย driver ไม่รองรับคือการโกหกและอาจ crash

extension หลักของ DXVK ตัวอื่นมีครบ

## crash

`vkQueueSubmit` index 1495 เริ่มทำงานแล้วไม่ return เลย (เกิด ~3 ms หลัง
present #162) ก่อนหน้านั้นทุก submit ใช้เวลา ≤4 ms

ตัว suspects แรกคือ **bufferDeviceAddress / `PhysicalStorageBufferAddresses`**
เพราะมี 12 shader ที่ใช้ capability นี้ และ baseline อ้างว่า
`bufferDeviceAddress=true` → เปิด `PVRMINE_MASK_BDA=1` เพื่อตัด path นี้

## ค่าที่ driver รายงานเกินจริง

- `maxPerStageDescriptorSampledImages = 4294967295` (`UINT32_MAX`)
- `maxPerStageDescriptorStorageImages = 4294967295`
- `maxMemoryAllocationSize = 8589934592` (8 GiB)
- heap เดียวขนาด ~7.8 GiB

DXVK ใช้ค่าเหล่านี้คำนวณขนาด/กลยุทธ์การ allocate จึงควร clamp ให้สมเหตุสมผล
M1 ใช้ขอบเขต: descriptor 65535, allocation 1 GiB, buffer range 256 MiB
(แก้ลงอย่างเดียว ไม่เพิ่มค่าที่ driver ทำไม่ได้)

## M1 ทำอะไร

| env | ค่าเริ่มต้น | ผล |
|---|---|---|
| `PVRMINE_CLAMP_LIMITS` | `1` | ลดค่าที่เกินจริงตามข้างบน |
| `PVRMINE_MEMORY_BUDGET` | `1` | เพิ่ม `VK_EXT_memory_budget` และเติม heap budget |
| `PVRMINE_MASK_BDA` | `0` | รายงาน `bufferDeviceAddress=false` |
| `PVRMINE_PRESENT_MODE` | ไม่ตั้ง | `fifo` / `immediate` / `mailbox` |

`PVRMINE_DISABLE=1` ทำให้ทุกอย่างนิ่งสนิท (ไม่ rewrite ไม่ log)

รายละเอียดเพิ่มเติม: [M1-QUIRKS.md](M1-QUIRKS.md)

## ลำดับการทดสอบบนเครื่อง

```bash
# 1. ควบคุม: M1 ค่าเริ่มต้น (clamp + memory budget)
PVRMINE_DISABLE=0 ./run-game

# 2. สมมติฐาน present mode
PVRMINE_PRESENT_MODE=fifo ./run-game

# 3. สมมติฐาน BDA crash
PVRMINE_MASK_BDA=1 ./run-game

# 4. ควบคุมแบบนิ่งสนิท
PVRMINE_DISABLE=1 ./run-game
```

เปรียบเทียบ record `quirk` และ baseline `formatSupport` ของ
`VK_FORMAT_G8_B8R8_2PLANE_420_UNORM` ระหว่างรอบ

## ข้อมูลที่ยังต้องขอ

- ชื่อเกมและเวอร์ชัน DXVK ที่ใช้
- `adb logcat -s PVRMINE` ช่วง crash (ถ้าทำได้)
- screenshot อาการจอเขียว (เขียวทั้งจอ หรือเฉพาะวิดีโอ/UI)
