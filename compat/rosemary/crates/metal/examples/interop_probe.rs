//! Asks the real device which interop routes can back a capture texture.
//!
//! Built in the container, run on the host: the builder image has no driver.

use ash::vk;

const WIDTH: u32 = 992;
const HEIGHT: u32 = 656;
const FORMAT: vk::Format = vk::Format::B8G8R8A8_UNORM;

fn main() {
    let entry = unsafe { ash::Entry::load() }.expect("no Vulkan loader");
    let app = vk::ApplicationInfo::default().api_version(vk::API_VERSION_1_2);
    let create = vk::InstanceCreateInfo::default().application_info(&app);
    let instance = unsafe { entry.create_instance(&create, None) }.expect("no instance");
    let physical = unsafe { instance.enumerate_physical_devices() }.unwrap()[0];
    let properties = unsafe { instance.get_physical_device_properties(physical) };
    let name = properties.device_name_as_c_str().unwrap().to_string_lossy();
    println!("device: {name}");

    let available: Vec<String> = unsafe { instance.enumerate_device_extension_properties(physical) }
        .unwrap()
        .iter()
        .map(|e| e.extension_name_as_c_str().unwrap().to_string_lossy().into_owned())
        .collect();
    let has = |n: &str| available.iter().any(|a| a == n);
    println!("ext external_memory_fd:      {}", has("VK_KHR_external_memory_fd"));
    println!("ext external_memory_dma_buf: {}", has("VK_EXT_external_memory_dma_buf"));
    println!("ext external_memory_host:    {}", has("VK_EXT_external_memory_host"));
    println!("ext image_drm_format_modifier: {}", has("VK_EXT_image_drm_format_modifier"));

    let memory = unsafe { instance.get_physical_device_memory_properties(physical) };
    for i in 0..memory.memory_type_count {
        let f = memory.memory_types[i as usize].property_flags;
        if f.contains(vk::MemoryPropertyFlags::HOST_VISIBLE) {
            println!(
                "memory type {i}: host-visible{}",
                if f.contains(vk::MemoryPropertyFlags::DEVICE_LOCAL) { " + device-local" } else { "" }
            );
        }
    }

    // Can a LINEAR image of the capture format be created and exported?
    let mut external = vk::ExternalMemoryImageCreateInfo::default()
        .handle_types(vk::ExternalMemoryHandleTypeFlags::DMA_BUF_EXT);
    let info = vk::ImageCreateInfo::default()
        .image_type(vk::ImageType::TYPE_2D)
        .format(FORMAT)
        .extent(vk::Extent3D { width: WIDTH, height: HEIGHT, depth: 1 })
        .mip_levels(1)
        .array_layers(1)
        .samples(vk::SampleCountFlags::TYPE_1)
        .tiling(vk::ImageTiling::LINEAR)
        .usage(vk::ImageUsageFlags::COLOR_ATTACHMENT | vk::ImageUsageFlags::TRANSFER_SRC | vk::ImageUsageFlags::SAMPLED)
        .initial_layout(vk::ImageLayout::UNDEFINED)
        .push_next(&mut external);

    let queue_family = 0u32;
    let priorities = [1.0f32];
    let queue = vk::DeviceQueueCreateInfo::default()
        .queue_family_index(queue_family)
        .queue_priorities(&priorities);
    let wanted = [
        c"VK_KHR_external_memory_fd".as_ptr(),
        c"VK_EXT_external_memory_dma_buf".as_ptr(),
        c"VK_EXT_external_memory_host".as_ptr(),
    ];
    let queues = [queue];
    let device_create = vk::DeviceCreateInfo::default()
        .queue_create_infos(&queues)
        .enabled_extension_names(&wanted);
    let device = unsafe { instance.create_device(physical, &device_create, None) }.expect("no device");

    let image = unsafe { device.create_image(&info, None) };
    match image {
        Err(e) => println!("LINEAR exportable image: REFUSED ({e:?})"),
        Ok(image) => {
            let req = unsafe { device.get_image_memory_requirements(image) };
            println!("LINEAR exportable image: ok, {} bytes, typeBits {:#x}", req.size, req.memory_type_bits);
            let mut host_visible = None;
            let mut both = None;
            for i in 0..memory.memory_type_count {
                if req.memory_type_bits & (1 << i) == 0 {
                    continue;
                }
                let f = memory.memory_types[i as usize].property_flags;
                if f.contains(vk::MemoryPropertyFlags::HOST_VISIBLE) {
                    host_visible.get_or_insert(i);
                    if f.contains(vk::MemoryPropertyFlags::DEVICE_LOCAL) {
                        both.get_or_insert(i);
                    }
                }
            }
            println!("  bindable host-visible type: {host_visible:?}");
            println!("  bindable host-visible + device-local type: {both:?}");

            if let Some(index) = both.or(host_visible) {
                let mut export = vk::ExportMemoryAllocateInfo::default()
                    .handle_types(vk::ExternalMemoryHandleTypeFlags::DMA_BUF_EXT);
                let mut dedicated = vk::MemoryDedicatedAllocateInfo::default().image(image);
                let alloc = vk::MemoryAllocateInfo::default()
                    .allocation_size(req.size)
                    .memory_type_index(index)
                    .push_next(&mut export)
                    .push_next(&mut dedicated);
                match unsafe { device.allocate_memory(&alloc, None) } {
                    Err(e) => println!("  export-allocate: REFUSED ({e:?})"),
                    Ok(mem) => {
                        let bound = unsafe { device.bind_image_memory(image, mem, 0) };
                        println!("  bind: {:?}", bound.map(|_| "ok"));
                        let mapped = unsafe { device.map_memory(mem, 0, req.size, vk::MemoryMapFlags::empty()) };
                        println!("  cpu map: {}", if mapped.is_ok() { "ok" } else { "REFUSED" });
                        let layout = unsafe {
                            device.get_image_subresource_layout(
                                image,
                                vk::ImageSubresource { aspect_mask: vk::ImageAspectFlags::COLOR, mip_level: 0, array_layer: 0 },
                            )
                        };
                        println!("  rowPitch: {} (tight would be {})", layout.row_pitch, WIDTH * 4);
                        let fd_api = ash::khr::external_memory_fd::Device::new(&instance, &device);
                        let get = vk::MemoryGetFdInfoKHR::default()
                            .memory(mem)
                            .handle_type(vk::ExternalMemoryHandleTypeFlags::DMA_BUF_EXT);
                        match unsafe { fd_api.get_memory_fd(&get) } {
                            Ok(fd) => println!("  dma-buf export: ok (fd {fd})"),
                            Err(e) => println!("  dma-buf export: REFUSED ({e:?})"),
                        }
                    }
                }
            }
        }
    }
    println!("probe done");
}
