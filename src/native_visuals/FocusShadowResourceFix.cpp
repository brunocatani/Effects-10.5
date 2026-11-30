#include "PCH.h"

#include "native_visuals/FocusShadowResourceFix.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <atomic>

namespace effects_10_5::native_visuals
{
    namespace
    {
        constexpr UINT kFocusShadowResourceSlot = 5;
        constexpr UINT kFocusShadowMapWidth = 8192;
        constexpr UINT kFocusShadowMapHeight = 8192;
        constexpr UINT kFocusShadowMapArraySize = 4;

        std::atomic_flag resourceWriter = ATOMIC_FLAG_INIT;
        Microsoft::WRL::ComPtr<ID3D11Resource> focusShadowResource;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> focusShadowView;
        std::atomic_uintptr_t resourceIdentity{};
        std::atomic_uint64_t exactTargetsObserved{};
        std::atomic_uint64_t viewsCreated{};
        std::atomic_uint64_t createFailures{};
        std::atomic_uint64_t lockDrops{};
        std::atomic_uint64_t bindingAttempts{};
        std::atomic_uint64_t bindingsApplied{};
        std::atomic_uint64_t bindingsAlreadyCorrect{};
        std::atomic_uint64_t bindingsUnavailable{};
        std::atomic_uint64_t bindingsRestored{};
        std::atomic_uint32_t lastCreateResult{};

        [[nodiscard]] bool exactFocusShadowMap(
            const D3D11_DEPTH_STENCIL_VIEW_DESC& view,
            const D3D11_TEXTURE2D_DESC& texture) noexcept
        {
            return view.Format == DXGI_FORMAT_D16_UNORM &&
                view.ViewDimension == D3D11_DSV_DIMENSION_TEXTURE2DARRAY &&
                view.Texture2DArray.MipSlice == 0 &&
                view.Texture2DArray.FirstArraySlice == 0 &&
                view.Texture2DArray.ArraySize == 1 &&
                texture.Format == DXGI_FORMAT_R16_TYPELESS &&
                texture.Width == kFocusShadowMapWidth &&
                texture.Height == kFocusShadowMapHeight &&
                texture.ArraySize == kFocusShadowMapArraySize &&
                texture.MipLevels >= 1 &&
                texture.SampleDesc.Count == 1 &&
                (texture.BindFlags & D3D11_BIND_DEPTH_STENCIL) != 0 &&
                (texture.BindFlags & D3D11_BIND_SHADER_RESOURCE) != 0;
        }
    }

    void observeExactFocusShadowMapTarget(
        ID3D11DepthStencilView* depthTarget) noexcept
    {
        if (!depthTarget) {
            return;
        }
        D3D11_DEPTH_STENCIL_VIEW_DESC viewDescription{};
        depthTarget->GetDesc(&viewDescription);
        ID3D11Resource* acquiredResource{};
        depthTarget->GetResource(&acquiredResource);
        Microsoft::WRL::ComPtr<ID3D11Resource> resource;
        resource.Attach(acquiredResource);
        if (!resource) {
            return;
        }
        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        if (FAILED(resource.As(&texture))) {
            return;
        }
        D3D11_TEXTURE2D_DESC textureDescription{};
        texture->GetDesc(&textureDescription);
        if (!exactFocusShadowMap(viewDescription, textureDescription)) {
            return;
        }
        exactTargetsObserved.fetch_add(1, std::memory_order_relaxed);
        const auto identity = reinterpret_cast<std::uintptr_t>(resource.Get());
        if (resourceIdentity.load(std::memory_order_acquire) == identity) {
            return;
        }
        if (resourceWriter.test_and_set(std::memory_order_acquire)) {
            lockDrops.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        if (focusShadowResource.Get() == resource.Get() && focusShadowView) {
            resourceIdentity.store(identity, std::memory_order_release);
            resourceWriter.clear(std::memory_order_release);
            return;
        }

        Microsoft::WRL::ComPtr<ID3D11Device> device;
        resource->GetDevice(device.ReleaseAndGetAddressOf());
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> candidate;
        auto result = E_POINTER;
        if (device) {
            D3D11_SHADER_RESOURCE_VIEW_DESC description{};
            description.Format = DXGI_FORMAT_R16_UNORM;
            description.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
            description.Texture2DArray.MostDetailedMip = 0;
            description.Texture2DArray.MipLevels = 1;
            description.Texture2DArray.FirstArraySlice = 0;
            description.Texture2DArray.ArraySize = kFocusShadowMapArraySize;
            result = device->CreateShaderResourceView(
                resource.Get(),
                &description,
                candidate.ReleaseAndGetAddressOf());
        }
        lastCreateResult.store(
            static_cast<std::uint32_t>(result),
            std::memory_order_relaxed);
        if (SUCCEEDED(result) && candidate) {
            focusShadowResource = resource;
            focusShadowView = candidate;
            resourceIdentity.store(identity, std::memory_order_release);
            viewsCreated.fetch_add(1, std::memory_order_relaxed);
        } else {
            createFailures.fetch_add(1, std::memory_order_relaxed);
        }
        resourceWriter.clear(std::memory_order_release);
    }

    ScopedFocusShadowMapBinding::ScopedFocusShadowMapBinding(
        ID3D11DeviceContext* context,
        const bool enabled) noexcept
    {
        if (!enabled || !context) {
            return;
        }
        bindingAttempts.fetch_add(1, std::memory_order_relaxed);
        if (resourceWriter.test_and_set(std::memory_order_acquire)) {
            lockDrops.fetch_add(1, std::memory_order_relaxed);
            bindingsUnavailable.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        auto* replacement = focusShadowView.Get();
        if (replacement) {
            replacement->AddRef();
        }
        resourceWriter.clear(std::memory_order_release);
        if (!replacement) {
            bindingsUnavailable.fetch_add(1, std::memory_order_relaxed);
            return;
        }

        context->PSGetShaderResources(
            kFocusShadowResourceSlot,
            1,
            &original_);
        if (original_ == replacement) {
            original_->Release();
            original_ = nullptr;
            replacement->Release();
            bindingsAlreadyCorrect.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        context->PSSetShaderResources(
            kFocusShadowResourceSlot,
            1,
            &replacement);
        replacement->Release();
        context_ = context;
        applied_ = true;
        bindingsApplied.fetch_add(1, std::memory_order_relaxed);
    }

    ScopedFocusShadowMapBinding::~ScopedFocusShadowMapBinding() noexcept
    {
        if (!applied_ || !context_) {
            return;
        }
        context_->PSSetShaderResources(
            kFocusShadowResourceSlot,
            1,
            &original_);
        if (original_) {
            original_->Release();
        }
        bindingsRestored.fetch_add(1, std::memory_order_relaxed);
    }

    FocusShadowResourceFixSnapshot focusShadowResourceFixSnapshot() noexcept
    {
        FocusShadowResourceFixSnapshot output;
        output.exactTargetsObserved = exactTargetsObserved.load(
            std::memory_order_relaxed);
        output.viewsCreated = viewsCreated.load(std::memory_order_relaxed);
        output.createFailures = createFailures.load(std::memory_order_relaxed);
        output.lockDrops = lockDrops.load(std::memory_order_relaxed);
        output.bindingAttempts = bindingAttempts.load(
            std::memory_order_relaxed);
        output.bindingsApplied = bindingsApplied.load(
            std::memory_order_relaxed);
        output.bindingsAlreadyCorrect = bindingsAlreadyCorrect.load(
            std::memory_order_relaxed);
        output.bindingsUnavailable = bindingsUnavailable.load(
            std::memory_order_relaxed);
        output.bindingsRestored = bindingsRestored.load(
            std::memory_order_relaxed);
        output.lastCreateResult = lastCreateResult.load(
            std::memory_order_relaxed);
        output.resourceIdentity = resourceIdentity.load(
            std::memory_order_acquire);
        return output;
    }
}
