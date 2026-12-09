#pragma once

// Counter indices shared by tests/host/fake_vulkan.cpp and test_proxy.cpp.
enum FakeCounter {
  FAKE_ENUM_VERSION = 0,
  FAKE_CREATE_INSTANCE = 1,
  FAKE_CREATE_DEVICE = 2,
  FAKE_CREATE_IMAGE = 3,
  FAKE_DESTROY_IMAGE = 4,
  FAKE_CREATE_SHADER = 5,
  FAKE_DESTROY_SHADER = 6,
  FAKE_ALLOCATE_MEMORY = 7,
  FAKE_FREE_MEMORY = 8,
  FAKE_BARRIER = 9,
  FAKE_BARRIER2 = 10,
  FAKE_SUBMIT = 11,
  FAKE_SUBMIT2 = 12,
  FAKE_PRESENT = 13,
  FAKE_SWAPCHAIN = 14,
};
