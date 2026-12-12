//! Surface pixels the device and the CPU reach through one allocation.
//!
//! A capture buffer has to be two things at once: the bytes CoreVideo hands
//! out, and an image Metal can render into. A LINEAR image in host-visible
//! memory is both, and exporting it as a dma-buf lets OpenGL alias it too.

use ash::vk;

use super::Gpu;

/// `DRM_FORMAT_ARGB8888`, which is BGRA byte order on a little-endian host.
const DRM_FORMAT_ARGB8888: u32 = u32::from_le_bytes(*b"AR24");
const DRM_FORMAT_MOD_LINEAR: u64 = 0;
/// CoreVideo's `kCVPixelFormatType_32BGRA`.
const BGRA: u32 = u32::from_be_bytes(*b"BGRA");

/// One exported image, owning everything it took to make.
pub(crate) struct Exported {
    gpu: &'static Gpu,
    image: vk::Image,
    memory: vk::DeviceMemory,
    width: u32,
    height: u32,
}

impl Exported {
    pub(crate) fn image(&self) -> vk::Image {
        self.image
    }

    pub(crate) fn width(&self) -> u32 {
        self.width
    }

    pub(crate) fn height(&self) -> u32 {
        self.height
    }
}

// SAFETY: every field is owned here and touched only through the device,
// which Vulkan allows from any thread for these calls.
unsafe impl Send for Exported {}
// SAFETY: as above.
unsafe impl Sync for Exported {}

impl Drop for Exported {
    fn drop(&mut self) {
        // Deferred, because the guest releases its capture buffer from a
        // video thread while the GPU may still be reading the frame.
        // `vkFreeMemory` unmaps, and a null view is ignored.
        self.gpu.destroy_image(super::GpuImage {
            image: self.image,
            memory: Some(self.memory),
            view: vk::ImageView::null(),
            format: vk::Format::B8G8R8A8_UNORM,
            aspect: vk::ImageAspectFlags::COLOR,
            width: self.width,
            height: self.height,
            ..super::GpuImage::none()
        });
    }
}

pub(crate) struct Exporter {
    gpu: &'static Gpu,
}

/// Offer this device's memory to every surface made from now on.
pub(crate) fn register(gpu: &'static Gpu) {
    if gpu.dmabuf.is_none() {
        return;
    }
    iosurface::set_allocator(Box::leak(Box::new(Exporter { gpu })));
}

impl Exporter {
    /// The memory type to back `requirements`, preferring memory the device
    /// owns: with resizable BAR it is both device-local and mappable, which
    /// keeps the encoder's reads off the PCIe bus.
    fn memory_type(&self, requirements: &vk::MemoryRequirements) -> Option<u32> {
        let memory = &self.gpu.memory;
        let usable = |index: u32, wanted: vk::MemoryPropertyFlags| {
            (requirements.memory_type_bits & (1 << index) != 0)
                .then(|| memory.memory_types[index as usize].property_flags)
                .is_some_and(|flags| flags.contains(wanted))
        };
        let visible = vk::MemoryPropertyFlags::HOST_VISIBLE;
        let local = visible | vk::MemoryPropertyFlags::DEVICE_LOCAL;
        (0..memory.memory_type_count)
            .find(|index| usable(*index, local))
            .or_else(|| (0..memory.memory_type_count).find(|index| usable(*index, visible)))
    }
}

impl iosurface::SurfaceAllocator for Exporter {
    fn allocate(
        &self,
        width: usize,
        height: usize,
        fourcc: u32,
    ) -> Option<iosurface::Allocation> {
        if fourcc != BGRA {
            return None;
        }
        let dmabuf = self.gpu.dmabuf.as_ref()?;
        let device = &self.gpu.device;
        let mut external = vk::ExternalMemoryImageCreateInfo::default()
            .handle_types(vk::ExternalMemoryHandleTypeFlags::DMA_BUF_EXT);
        let info = vk::ImageCreateInfo::default()
            .image_type(vk::ImageType::TYPE_2D)
            .format(vk::Format::B8G8R8A8_UNORM)
            .extent(vk::Extent3D {
                width: u32::try_from(width).ok()?,
                height: u32::try_from(height).ok()?,
                depth: 1,
            })
            .mip_levels(1)
            .array_layers(1)
            .samples(vk::SampleCountFlags::TYPE_1)
            .tiling(vk::ImageTiling::LINEAR)
            .usage(
                vk::ImageUsageFlags::COLOR_ATTACHMENT
                    | vk::ImageUsageFlags::TRANSFER_SRC
                    | vk::ImageUsageFlags::TRANSFER_DST
                    | vk::ImageUsageFlags::SAMPLED,
            )
            .sharing_mode(vk::SharingMode::EXCLUSIVE)
            .initial_layout(vk::ImageLayout::UNDEFINED)
            .push_next(&mut external);
        // SAFETY: a described image on a live device.
        let image = unsafe { device.create_image(&info, None) }.ok()?;
        let fail = |gpu: &'static Gpu, image| {
            // SAFETY: created just above and not yet bound.
            unsafe { gpu.device.destroy_image(image, None) };
            None
        };
        // SAFETY: an image this call made.
        let requirements = unsafe { device.get_image_memory_requirements(image) };
        let Some(index) = self.memory_type(&requirements) else {
            return fail(self.gpu, image);
        };
        let mut export = vk::ExportMemoryAllocateInfo::default()
            .handle_types(vk::ExternalMemoryHandleTypeFlags::DMA_BUF_EXT);
        let mut dedicated = vk::MemoryDedicatedAllocateInfo::default().image(image);
        let allocate = vk::MemoryAllocateInfo::default()
            .allocation_size(requirements.size)
            .memory_type_index(index)
            .push_next(&mut export)
            .push_next(&mut dedicated);
        // SAFETY: a described allocation on a live device.
        let Ok(memory) = (unsafe { device.allocate_memory(&allocate, None) }) else {
            return fail(self.gpu, image);
        };
        let owned = Exported {
            gpu: self.gpu,
            image,
            memory,
            width: info.extent.width,
            height: info.extent.height,
        };
        // SAFETY: both were made here, and the image is unbound.
        if unsafe { device.bind_image_memory(image, memory, 0) }.is_err() {
            return None;
        }
        // SAFETY: host-visible memory this call allocated.
        let mapping = unsafe {
            device.map_memory(memory, 0, requirements.size, vk::MemoryMapFlags::empty())
        }
        .ok()?;
        // SAFETY: a bound image, asked about its only colour plane.
        let layout = unsafe {
            device.get_image_subresource_layout(
                image,
                vk::ImageSubresource {
                    aspect_mask: vk::ImageAspectFlags::COLOR,
                    mip_level: 0,
                    array_layer: 0,
                },
            )
        };
        let get = vk::MemoryGetFdInfoKHR::default()
            .memory(memory)
            .handle_type(vk::ExternalMemoryHandleTypeFlags::DMA_BUF_EXT);
        // SAFETY: memory allocated for export, on a device with the entry point.
        let fd = unsafe { dmabuf.memory_fd.get_memory_fd(&get) }.ok()?;
        // SAFETY: a fresh descriptor the driver just handed over.
        let fd = unsafe { <std::os::fd::OwnedFd as std::os::fd::FromRawFd>::from_raw_fd(fd) };
        Some(iosurface::Allocation {
            // SAFETY: inside the mapping, which covers the whole allocation.
            memory: unsafe { mapping.cast::<u8>().add(layout.offset as usize) },
            bytes_per_row: layout.row_pitch as usize,
            alloc_size: requirements.size as usize,
            dmabuf: Some(iosurface::Dmabuf {
                fd,
                fourcc: DRM_FORMAT_ARGB8888,
                modifier: DRM_FORMAT_MOD_LINEAR,
                offset: layout.offset as u32,
                stride: layout.row_pitch as u32,
            }),
            handle: Box::new(owned),
        })
    }
}
