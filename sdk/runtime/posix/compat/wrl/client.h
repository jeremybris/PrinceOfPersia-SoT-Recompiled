#pragma once
// Linux: a pointer holder with ComPtr's name, for gpu/ext.h's declarations (see d3d12.h beside this folder)
namespace Microsoft::WRL {
template <typename T>
class ComPtr {
public:
    ComPtr() = default;
    T* Get() const { return p_; }
    explicit operator bool() const { return p_ != nullptr; }

private:
    T* p_ = nullptr;
};
}  // namespace Microsoft::WRL
