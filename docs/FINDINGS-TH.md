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

---

# อัปเดต M2 — log 5007 (169 วินาที)

รันด้วย `PVRMINE_MASK_BDA=1` + `PVRMINE_PRESENT_MODE=fifo`:

| รายการ | ค่า |
|---|---|
| events | 36,021 ใน 169.1 วินาที |
| submit begin/end | 15,965 / 15,965 — **ไม่ crash แล้ว** |
| ผลลัพธ์ที่ไม่ใช่ `VK_SUCCESS` | **0** |
| presents | 1,539 ใน 158.7 วินาที (~9.7 fps) |
| swapchain | 3 อัน เป็น `B8G8R8A8_UNORM` + `SRGB_NONLINEAR` 800x600 |
| shader ไม่ซ้ำ | 191 |

สรุป: crash ที่ submit 1495 หายไปหลัง mask BDA + FIFO และไม่มี API ใดล้มเหลว
เหลือปัญหาเดียวคือ **ภาพเขียว** ซึ่งเป็นการเพี้ยนของสี ไม่ใช่ API error

หลักฐานภาพ: screenshot 2026-12-09 07:51 บริเวณหน้าต่างเกมเป็นสีเขียวทึบ
(~RGB 2,78,2 ในสีที่พบมากที่สุด) มีเนื้อหาแดง/เหลืองเล็กน้อยอยู่ข้างใน

เส้นทาง present ไม่ได้ใช้ `vkCmdBlitImage` ตรง ๆ แต่ DXVK ใช้ fragment shader
ของ swapchain blitter (hash `0x06338e06016127a6`, variant `0x6a5594164410d595`)
อ่าน swapchain ด้วย `OpImageFetch` แล้วเขียน `o_color` ดังนั้นสีสุดท้ายขึ้นกับ
shader/pipeline นี้และการจัดการ BGRA/RGBA ของ compositor

## สวิตช์ M2 (ปิดทั้งหมดโดยค่าเริ่มต้น)

| env | ค่าเริ่มต้น | ผล |
|---|---|---|
| `PVRMINE_SURFACE_FORMAT` | ไม่ตั้ง | บังคับ format ที่ต้องการ เช่น `bgra8`, `rgba8`, `rgba16f` |
| `PVRMINE_SURFACE_FORMAT_HIDE` | `1` | ซ่อน format 8-bit คู่แข่ง เพื่อบังคับให้ DXVK เลือก |
| `PVRMINE_SHADER_SWIZZLE` | ไม่ตั้ง | สลับ component ของ fragment output เช่น `bgra` |
| `PVRMINE_SWIZZLE_HASH` | `0` | จำกัดการแก้ที่ shader hash เดียว |
| `PVRMINE_SWIZZLE_ALL` | `0` | แก้ทุก vec4 output (รวม blit ของ Winlator) |
| `PVRMINE_MASK_EXT` | ไม่ตั้ง | ซ่อน device extension ที่ระบุ (คั่นด้วย comma) |
| `PVRMINE_DUMP_FRAME` | `0` | dump ภาพ present ลำดับที่ N เป็น PPM |
| `PVRMINE_DUMP_ADD_TRANSFER` | `1` | เพิ่ม `TRANSFER_SRC` ให้ swapchain ตอน dump |

## ลำดับทดลอง

```bash
# 1. ภาพใน swapchain เขียวหรือยัง? (ดู frame-300.ppm และ event "dump")
PVRMINE_DUMP_FRAME=300 ./run-game

# 2. สลับ format ที่ DXVK เลือก
PVRMINE_SURFACE_FORMAT=bgra8 ./run-game
PVRMINE_SURFACE_FORMAT=rgba8 ./run-game

# 3. สลับ R/B ใน present shader
PVRMINE_SHADER_SWIZZLE=bgra ./run-game

# 4. เจาะจง shader
PVRMINE_SHADER_SWIZZLE=bgra PVRMINE_SWIZZLE_HASH=0x06338e06016127a6 ./run-game

# 5. blit path ของ Winlator
PVRMINE_SHADER_SWIZZLE=bgra PVRMINE_SWIZZLE_ALL=1 ./run-game
```

ถ้า `frame-N.ppm` ถูกต้องแต่จอยังเขียว = ปัญหาอยู่ที่ present/compositor
ถ้า PPM เขียวตั้งแต่ต้น = ปัญหาอยู่ก่อน present (render target / NV12 / decode)

รายละเอียดเพิ่มเติม: [M2-COLOR.md](M2-COLOR.md)

---

# อัปเดตผลทดสอบ M2 (log 17076, `bgra` + dump frame 300)

| รายการ | ค่า |
|---|---|
| events | 38,783 ใน 137.2 วินาที |
| presents | 1,862 |
| ผลลัพธ์ไม่สำเร็จ | present `VK_SUBOPTIMAL_KHR` 1 ครั้ง ที่เหลือ SUCCESS |
| shader สร้างสำเร็จ | 187/187 |

1. **swizzle `bgra` สลับทั้งจอ** (ปุ่มชมพูกลายเป็นม่วง): signature เดิม
   patch ไป 14 shader รวม shader ฉากเกม 389 KB และ MSAA resolve
   เพราะ DXVK ใช้ `OpImageFetch`+shuffle ในการ sample texture ทั่วไป
   → สรุปว่า swapchain หลักถูกต้องอยู่แล้ว ให้ปิด swizzle ไว้ (แก้
   signature ใน 0.3.1 ให้แคบลง เหลือเฉพาะ present shader จริง 2 ตัว)
2. **พื้นหลังเมนูเขียว `(0,77,0)` คงที่ทั้งผืน**: พื้นหลังเมนูคือวิดีโอ
   2560x1440 เป็น NV12 ล้วน (69 รูป เริ่มวินาทีที่ 30.8) สมมติฐานหลักคือ
   YCbCr conversion ของ PowerVR พัง (คืน luma ออกช่อง G, chroma หาย)
   ทดสอบต่อ: `PVRMINE_MASK_EXT=VK_KHR_sampler_ycbcr_conversion`
3. **frame dump ไม่ทำงานเลย**: 0 dump events ทุก log ไม่มีไฟล์
   `frame-300.ppm` (โค้ดเดิม return เงียบไป logcat) — แก้ใน 0.3.1 ให้
   emit `dump/failed` พร้อมเหตุผลลง JSONL
4. **ตัวละครหญิงกลางฉากหาย**: log เดิมไม่มี draw/pipeline instrumentation
   จึงบอกไม่ได้ว่า draw ถูกข้าม วาดโปร่งใส หรือ vertex พัง และ screenshot
   21:46 นั้นรันพร้อม swizzle กว้างเกินไปด้วย ต้อง retest แบบไม่ใช้ swizzle
   ก่อน แล้วเพิ่ม draw logging ใน M3

แผนเต็ม: [M3-PLAN.md](M3-PLAN.md)

---

# อัปเดต M3 — ผลทดสอบ 0.3.1 (log 16547) และสิ่งที่ลงมือแล้ว

ทดสอบด้วย swizzle ปิด + `PVRMINE_MASK_EXT=VK_KHR_sampler_ycbcr_conversion`
+ `PVRMINE_DUMP_FRAME=300` (38k events, presents 1,879):

- mask extension ทำงานจริง (141 → 140) แต่**พื้นหลังเมนูยังเขียวและตัวละคร
  ยังหายเหมือนเดิม** → ตัดสมมติฐาน YCbCr sampler ออกได้ (DXVK น่าจะ sample
  แยก plane เอง)
- ตัวละครหายทั้งที่ปิด swizzle แล้ว = อาการเดิมตั้งแต่ M1 ไม่ใช่ผลข้างเคียง M2
- dump พลาดด้วยเหตุผลที่เห็นชัดใน log แล้ว: `swapchain-not-registered`
  เจอต้นตอ 2 จุดในโค้ด: (1) device destroy ตัวใดตัวหนึ่งล้าง registry
  swapchain ทั้งหมด (DXVK สร้างหลาย device) (2) ตัวนับเฟรมแยกตาม device
  ทำให้ "frame 300" ยิงคนละเวลา — แก้ทั้งคู่ใน M3 แล้ว (global counter +
  ไม่ล้าง registry + lazy registration)

M3.1 ที่ลงมือแล้ว (v0.4.0-m3):

- hook สร้าง pipeline: เห็นทันทีว่า pipeline ไหน FAILED และใช้ shader
  hash ไหนในแต่ละ stage
- hook draw ทุกแบบ: สรุปจำนวน draw/index/dispatch ต่อ pipeline ทุก present
  พร้อม descriptor set และ push constant ล่าสุดของ draw นั้น
- hook สร้าง sampler: log ถ้ามี YCbCr conversion จริง
- fallback ใหม่ `PVRMINE_MASK_FEATURES=shaderDrawParameters,shaderClipDistance`
  ซ่อน feature bit ที่ระบุ เพื่อบังคับ DXVK เลือก shader variant สำรอง

รอบหน้าให้ส่ง log ชุดนี้กลับมา แล้วจะชี้ได้ว่าตัวละครตายที่ pipeline FAILED,
draw เป็นศูนย์, หรือ vertex พังจาก skinning ครับ

---

# อัปเดต M3.2 — log 5488 (0.4.0-m3) และ v0.4.1-m3

ผลจาก log `pvrmine-5488.jsonl` (45.8 วินาที, 301 present, 14,281 events):

- สร้าง pipeline 75 ตัว, **ไม่มีตัวไหน FAILED** — สมมติฐาน pipeline พังตกไป
- 44 pipeline มี draw จริง, 31 ตัวไม่เคยวาด (ส่วนใหญ่เป็น compute และมี
  graphics 1 ตัว: vertex `0x8b930f7ac2a8abf1`, geometry
  `0x4d1cfd8b29894cec`, fragment `0xdad77e84b032a860`)
- รอบนี้จับได้แค่หน้าคำเตือน ยังไม่เข้า gameplay จึงยังไม่เห็น draw ของ
  ตัวละคร; present หลักคือ `0xea55cd9c88b74e4e` + present blit fragment
  `0x06338e06016127a6`
- รูป NV12 (`G8_B8R8_2PLANE_420_UNORM`, `MUTABLE_FORMAT` +
  `EXTENDED_USAGE`, 2560x1440 / 1920x1088 / 1920x1080) 48 รูป โผล่ช่วง
  24.8–40.4 วินาที ตรงกับวิดีโอพื้นหลังหน้าคำเตือน
- **ไม่มี `sampler/ycbcr-create` เลย** → ตัดสมมติฐาน YCbCr conversion
  sampler ออกได้สนิท (DXVK sample แยก plane เอง)
- dump frame 300 ล้มเหลวด้วย `command-setup-submit-or-map-failed` และไม่มี
  ไฟล์ `frame-300.ppm`; log จบราวหนึ่ง submit หลัง dump จึงถือว่าเส้นทาง
  dump ยังน่าสงสัย

v0.4.1-m3 (M3.2) ที่ลงมือแล้ว:

- **dump แข็งแรงขึ้น**: ตาม queue family ที่เป็นเจ้าของ present queue จริง
  ผ่าน `vkGetDeviceQueue`/`vkGetDeviceQueue2`, log `VkResult` ของทุกขั้น,
  และรับ `PVRMINE_DUMP_FRAMES=300,900,1500` เพื่อจับหลายช่วงในรอบเดียว
- **pipeline/create** มีสถานะครบ: topology, polygon/cull/front-face,
  depth/stencil, blend ต่อ attachment, color write mask, sample count,
  vertex binding/attribute
- **draw/summary** มี firstVertex/firstIndex/vertexOffset, indirect count,
  vertex/index buffer ที่ bind อยู่ และ index type
- **view/create** บอก image format + view aspect (`PLANE_1` = chroma ของ
  NV12) พร้อม component mapping — เป็นหลักฐานตรงว่าสีเขียวมาจากบัฟเฟอร์
  หรือเกิดตอน present
- **สวิตช์ A/B ปิดโดยค่าเริ่มต้น**: `PVRMINE_FORCE_CULL_NONE`,
  `PVRMINE_FORCE_WIREFRAME`, `PVRMINE_FORCE_OPAQUE`,
  `PVRMINE_FORCE_FRONT_FACE=cw|ccw`

รอบหน้าที่ขอ:

```sh
PVRMINE_DUMP_FRAMES=300,900,1500 ./run-game
PVRMINE_DUMP_FRAMES=900 PVRMINE_FORCE_CULL_NONE=1 ./run-game
PVRMINE_DUMP_FRAMES=900 PVRMINE_FORCE_OPAQUE=1 ./run-game
```

อย่า export `PVRMINE_MASK_EXT` ในรอบนี้ เพราะ log 5488 ยัง mask
`VK_KHR_sampler_ycbcr_conversion` อยู่ทั้งที่ไม่ได้ช่วยอะไร

---

# อัปเดต M3.3 — log 12678 (0.4.1-m3) และ v0.4.2-m3

ผลจาก `pvrmine-12678.jsonl` (71.6 วินาที, 301 present, 164 pipeline,
13,736 draw summaries, dump frame 300 หนึ่งครั้ง):

- pipeline ตัวละครทุกตัว `SUCCESS` และ "วาดจริง" ทั้งหมด (เช่น
  `0xb40000703b2dca80` 4 draw/3456 index, `0xb40000703b2a2cc0`
  2 draw/12 index) — ปัญหาไม่ใช่ pipeline พัง
- pipeline ตัวละครไม่ได้เป็น indirect อย่างเดียว: draw ที่เห็นมี
  `lastIndirectCount:0` พร้อม index count จริง; มีเพียง
  `0xb40000703b3930a0` ที่เป็น indirect (index count ที่บันทึกได้ 0)
- fragment shader `0xe9f7bb60d7329c8e` **ไม่มี `OpKill`/`OpDemote`**
  → ตัดสมมติฐาน alpha test/discard ออก
- `PVRMINE_FORCE_CULL_NONE=1` patch จริง แต่ log ยังโชว์ `cullMode:2`
  เพราะไป log struct เดิม → ผล A/B อ่านไม่ได้ (แก้แล้วใน M3.3)
- `lastVertexBindings=0` ทุก draw เพราะยังไม่ hook
  `vkCmdBindVertexBuffers2`/`EXT` → เป็นช่องว่างของ instrumentation
  ไม่ใช่สาเหตุที่ตัวละครหาย
- อาการค้าง 2.157 วินาทีคือ dump: present 299 (69,448 ms) → dump submit →
  `vkWaitForFences` ได้ `VK_TIMEOUT` (2 s) ที่ 71,604 ms → present 300
  (71,605 ms) แล้ว log จบ; dump บล็อก present thread และ path ที่ fail
  ไป destroy fence/pool/buffer/memory ทั้งที่ GPU อาจยังใช้อยู่
  (เสี่ยง use-after-free) พร้อมรายงาน `queueFamily:4294967295` เพราะ
  lambda ไป resolve present queue ใหม่แทนที่จะใช้ family ของ pool

v0.4.2-m3 (M3.3) ที่ลงมือแล้ว:

- **pipeline/create log สถานะที่ patch แล้วจริง** (`patched:true`) +
  stencil front/back, depth bounds, dynamic-rendering formats, dynamic
  states, vertex attribute ครบ
- **hook `vkCmdBindVertexBuffers2`/`EXT`** ทำให้ `lastVertexBindings`,
  `lastVertexFirstOffset`, `lastVertexBuffer0` มีค่าจริง
- **hook `vkCmdDraw*IndirectCount`** และอ่าน indirect args จากบัฟเฟอร์
  host-visible ได้: `indirectArgsKnown`, `lastIndirectIndexCount`,
  `lastIndirectInstanceCount`, `lastIndirectCountValue` +
  event `draw/indirect-args`
- **ติดตาม buffer/memory และ map/unmap** เพื่ออ่าน indirect args โดย
  **ไม่** map/unmap ซ้ำทับ persistent mapping ของ DXVK
- **`PVRMINE_LOG_DESCRIPTORS=1`** log `descriptor/update` พร้อม
  `viewFormat` ของ texture ที่ bind (เห็น texture ผิด/ดำ/เขียวได้ตรง)
- **สวิตช์ใหม่ปิดโดยค่าเริ่มต้น**: `PVRMINE_FORCE_NO_STENCIL=1`,
  `PVRMINE_FORCE_DEPTH_ALWAYS=1` (ใช้ร่วมกับ `FORCE_OPAQUE`,
  `FORCE_CULL_NONE`, `FORCE_WIREFRAME` เดิม)
- **dump ปลอดภัยขึ้น**: timeout แล้วไม่ free fence/pool/buffer/memory
  ( leak + ปิด dump ที่เหลือ ), สร้าง pool บน family ของ swapchain,
  submit บน queue ที่อยู่ family เดียวกันจริง และรายงาน family นั้น

รอบหน้าที่ขอ (เน้นหลักฐาน ไม่เดา):

```sh
# baseline: ดู effective state + indirect args (ปิด dump ก่อน)
PVRMINE_DUMP_FRAMES= ./run-game

# แยกสมมติฐาน depth / stencil
PVRMINE_FORCE_NO_STENCIL=1 ./run-game
PVRMINE_FORCE_DEPTH_ALWAYS=1 ./run-game
```

สิ่งที่ต้องเห็นใน log ของ pipeline ตัวละคร: `lastVertexBindings > 0`,
`indirectArgsKnown:true` และ `lastIndirectIndexCount`/
`lastIndirectCountValue` ไม่เป็นศูนย์; ถ้าเป็นศูนย์หรือ `viewFormat`
เป็น `VK_FORMAT_UNDEFINED`/format ของ depth แปลว่า resource ตัวนั้นหาย
ตรงจุด
