#include "Renderer.h"

#include <CommonStates.h>
#include <SpriteBatch.h>
#include <WICTextureLoader.h>

#include "InputHandler.h"
#include "Menus/PrismaUIMenu.h"
#include "Menus/Utils.h"
#include "Utils/D3DStateGuard.h"
#include "Utils/DllLoader.h"

namespace PrismaUI {
    Renderer& Renderer::GetSingleton() {
        static Renderer instance;
        return instance;
    }

    bool Renderer::InitGraphics(HWND hwnd, ID3D11Device* d3dDevice, ID3D11DeviceContext* d3dContext) {
        _d3dDevice = d3dDevice;
        _d3dContext = d3dContext;
        _hWnd = hwnd;
        _screenSize = RE::BSGraphics::Renderer::GetSingleton()->GetScreenSize();

        try {
            _commonStates = std::make_unique<DirectX::CommonStates>(_d3dDevice);
            _spriteBatch = std::make_unique<DirectX::SpriteBatch>(_d3dContext);
            logger::info("DirectXTK SpriteBatch and CommonStates initialized");
        } catch (const std::exception& e) {
            logger::critical("Failed to initialize DirectXTK: {}", e.what());
            _commonStates.reset();
            _spriteBatch.reset();
            return false;
        }

        return true;
    }

    void Renderer::BeginRender() {
        [[unlikely]]
        if (!_isInitialized) {
            return;
        }

        if (auto* renderManager = RE::BSGraphics::Renderer::GetSingleton()) {
            const auto currentScreenSize = renderManager->GetScreenSize();
            if (currentScreenSize.width != 0 && currentScreenSize.height != 0 &&
                (currentScreenSize.width != _screenSize.width || currentScreenSize.height != _screenSize.height)) {
                _screenSize = currentScreenSize;
                _cefRuntime->Resize(_screenSize.width, _screenSize.height);
            }
        }

        _cefRuntime->UpdateOverlayTexture();
        _cefRuntime->BeginFrame();
    }

    void Renderer::EndRender() const {
        [[unlikely]]
        if (!_isInitialized) {
            return;
        }

        _cefRuntime->UpdateOverlayTexture();

        const auto overlayInfo = _cefRuntime->GetOverlayInfo();
        if (!overlayInfo.has_value()) {
            return;
        }

        // Keep the browser and input in output coordinates. The current render pass can have a smaller
        // viewport (e.g. startup with an upscaler), so map the entire browser surface to that viewport.
        D3D11_VIEWPORT viewport{};
        UINT viewportCount = 1;
        _d3dContext->RSGetViewports(&viewportCount, &viewport);
        if (viewportCount != 1 || viewport.Width <= 0 || viewport.Height <= 0) return;

        const RECT sourceRect{0, 0, static_cast<LONG>(overlayInfo->Width), static_cast<LONG>(overlayInfo->Height)};
        const Vector2 scale(viewport.Width / overlayInfo->Width, viewport.Height / overlayInfo->Height);
        if (scale.x != 1.f || scale.y != 1.f) {
            static bool logged = false;
            if (!logged) {
                logger::info("CEF overlay: mapping {}x{} to render viewport {}x{}", overlayInfo->Width,
                             overlayInfo->Height, viewport.Width, viewport.Height);
                logged = true;
            }
        }

        Utils::D3DStateGuard stateGuard(_d3dContext);
        _spriteBatch->SetViewport(viewport);
        _spriteBatch->Begin(DirectX::SpriteSortMode_Deferred, _commonStates->AlphaBlend());
        _spriteBatch->Draw(overlayInfo->Srv, Vector2::Zero, &sourceRect, DirectX::Colors::White, 0.f, Vector2::Zero,
                           scale, DirectX::SpriteEffects_None, 0.f);
        _spriteBatch->End();
    }

    bool Renderer::Initialize(Cef::CefRuntime* cefRuntime, InputHandler* inputHandler, HWND hwnd,
                              ID3D11Device* d3dDevice, ID3D11DeviceContext* d3dContext) {
        logger::info("Initialization...");
        if (!InitGraphics(hwnd, d3dDevice, d3dContext)) {
            return false;
        }

        auto ui = RE::UI::GetSingleton();
        ui->Register(Menus::PrismaUIMenu::MENU_NAME, Menus::PrismaUIMenu::Creator);
        Menus::ShowMenu(Menus::PrismaUIMenu::MENU_NAME);

        _cefRuntime = cefRuntime;
        _inputHandler = inputHandler;
        _isInitialized = true;

        logger::info("Initialized");
        return true;
    }

    void Renderer::Shutdown() {
        if (!_isInitialized) {
            return;
        }

        logger::info("Shutdown...");

        _spriteBatch.reset();
        _commonStates.reset();

        _cefRuntime = nullptr;
        _d3dDevice = nullptr;
        _d3dContext = nullptr;
        _hWnd = nullptr;
        _isInitialized = false;

        logger::info("Shutdown complete");
    }
}