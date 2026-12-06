#ifndef UIMANAGER_HPP
#define UIMANAGER_HPP

#include "../abstracts/abstract_manager.hpp"
#include "render_node/ui_render_node.hpp"
#include "ui_element.hpp"
#include "utils.hpp"
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_render.h>
#include <SDL3/SDL_video.h>
#include <map>
#include <unordered_set>

namespace gui::element {
    namespace manager {
        typedef std::function<void(const SDL_Event *)> EventHandler;

        class UiManager : public AbstractManager {
            SDL_Window *window = nullptr;
            SDL_Renderer *renderer = nullptr;
            ui::render::UiRenderNode *clickedElement = nullptr;
            bool clicked = false;
            ui::render::UiRenderNode *hoveredElement = nullptr;
            ui::render::UiRenderNode *focusedElement = nullptr;
            SDL_Rect clipRect;
            bool canChangeSize = true;
            bool windowFocused = false;

            ui::render::UiRenderNode *rootRenderNode = nullptr;
            SDL_Texture *renderedTexture = nullptr;

            std::map<Uint32, EventHandler> registeredSdlEventHandlers = {};
            std::unordered_set<Uint32> pressedKeys = {};

            void createRootElement() override;

            std::list<ui::render::UiRenderNode *> *updateModifiedElements(std::set<AbstractElement *> *currentElementsToUpdate);
            void prepareRenderNodes(UiElement *rootElement, ui::render::UiRenderNode *rootRenderNode,
                                    std::list<ui::render::UiRenderNode *> *nodesToRender);
            void computeNodesRelativeLayout(ui::render::UiRenderNode *node, const ui::Size *size = nullptr);
            void computeNodesFinalLayout(ui::render::UiRenderNode *node, const SDL_Rect *rootClipRect = nullptr);
            void computeElementLayout(ui::render::UiRenderNode *nodeToRender, ui::render::UiRenderNode *firstCommonAncestor);
            void createRenderedTexture(std::list<ui::render::UiRenderNode *> *nodesToRender, ui::render::UiRenderNode *firstCommonAncestor);

            ui::render::UiRenderNode *findCommonAncestor(std::list<ui::render::UiRenderNode *> *nodes);

            void renderElements(bool clear = true) const override;
            void update(std::set<AbstractElement *> *currentElementsToUpdate) override;

            void windowFocusGained();
            void windowFocusLost();
            void refreshAll();

            void focusNextElement();

            void focusPreviousElement();

            void updateRenderingData();

            // childElement must be a UiElement
            void addChildToRootElement(AbstractElement *childElement) override;

            /**
             * Returns the renderNode who corresponds to the given element.
             * If none found, returns nullptr;
             */
            ui::render::UiRenderNode *renderNodeOf(AbstractElement *element);

            /**
             * parentNode is the parent of the deleted nodes
             */
            void resetInvalidPointersOnNodesDeletion(const ui::render::UiRenderNode *parentNode, bool deleteUpdateElement = true);

            ui::render::UiRenderNode *hoveredLeafElement(SDL_Point *coordinates);

            void sendEventToUiRenderNodeElement(const event::Event *event, ui::render::UiRenderNode *leafNode);

        public:
            void processMouseEvent(const SDL_Event *event);

            UiManager(SDL_Window *window, SDL_Renderer *renderer, SDL_Rect *clipRect = nullptr);
            ~UiManager();

            void setClipRect(const SDL_Rect &clipRect) { this->clipRect = clipRect; }

            void processEvent(const SDL_Event *event);

            void scroll(int x, int y);

            void elementEvent(event::ElementEvent event, AbstractElement *caller) override;
        };
    } // namespace manager
} // namespace gui::element

#endif // UIMANAGER_HPP
