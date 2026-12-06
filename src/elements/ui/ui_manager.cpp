#include "ui_manager.hpp"
#include "render_node/ui_render_node.hpp"
#include "root_element.hpp"
#include "ui_element.hpp"
#include "utils.hpp"
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>
#include <cppcommons/node_utils.hpp>

namespace gui::element::manager {
    UiManager::UiManager(SDL_Window *window, SDL_Renderer *renderer, SDL_Rect *clipRect) : window{window}, renderer{renderer} {
        if (clipRect != nullptr) {
            this->clipRect = *clipRect;
            canChangeSize = false;
        }
        else {
            updateRenderingData();
        }

        registeredSdlEventHandlers.insert({SDL_EVENT_QUIT, [this](const SDL_Event *event) { this->status(Status::ENDED); }});
        registeredSdlEventHandlers.insert({SDL_EVENT_WINDOW_RESIZED, [this](const SDL_Event *event) { this->refreshAll(); }});
        registeredSdlEventHandlers.insert({SDL_EVENT_WINDOW_FOCUS_GAINED, [this](const SDL_Event *event) { this->windowFocusGained(); }});
        registeredSdlEventHandlers.insert({SDL_EVENT_WINDOW_MOUSE_ENTER, [this](const SDL_Event *event) { this->windowFocusGained(); }});
        registeredSdlEventHandlers.insert({SDL_EVENT_WINDOW_FOCUS_LOST, [this](const SDL_Event *event) { this->windowFocusLost(); }});
        registeredSdlEventHandlers.insert({SDL_EVENT_WINDOW_MOUSE_LEAVE, [this](const SDL_Event *event) { this->windowFocusLost(); }});
        registeredSdlEventHandlers.insert({SDL_EVENT_MOUSE_MOTION, [this](const SDL_Event *event) { this->processMouseEvent(event); }});
        registeredSdlEventHandlers.insert({SDL_EVENT_MOUSE_BUTTON_DOWN, [this](const SDL_Event *event) { this->processMouseEvent(event); }});
        registeredSdlEventHandlers.insert({SDL_EVENT_MOUSE_BUTTON_UP, [this](const SDL_Event *event) { this->processMouseEvent(event); }});
        registeredSdlEventHandlers.insert(
            {SDL_EVENT_MOUSE_WHEEL, [this](const SDL_Event *event) {
                 if (hoveredElement) {
                     const ui::event::MouseWheelEvent guiEvent = ui::event::MouseWheelEvent{ui::event::GuiEventType::EVENT_SCROLL,
                                                                                            event->wheel.mouse_x,
                                                                                            event->wheel.mouse_y,
                                                                                            event->button.button,
                                                                                            static_cast<float>(event->wheel.integer_x),
                                                                                            static_cast<float>(event->wheel.integer_y)};
                     sendEventToElementAndAncestors(&guiEvent, hoveredElement->baseElement());
                     scroll(guiEvent.scrollX, guiEvent.scrollY); // TODO: elements should be able to intercept the event (canvas for example)
                 }
             }});
        registeredSdlEventHandlers.insert({SDL_EVENT_KEY_DOWN, [this](const SDL_Event *sdlEvent) {
                                               this->pressedKeys.insert(sdlEvent->key.key);
                                               const ui::event::KeyEvent event =
                                                   ui::event::KeyEvent{ui::event::GuiEventType::EVENT_KEY_DOWN, sdlEvent->key.scancode,
                                                                       sdlEvent->key.key, sdlEvent->key.mod};
                                               this->sendEventToUiRenderNodeElement(&event, focusedElement);
                                           }});
        registeredSdlEventHandlers.insert({SDL_EVENT_KEY_UP, [this](const SDL_Event *sdlEvent) {
                                               this->pressedKeys.erase(sdlEvent->key.key);
                                               if (sdlEvent->key.key == SDLK_TAB) {
                                                   if (this->pressedKeys.find(SDLK_LSHIFT) != this->pressedKeys.cend()
                                                       || this->pressedKeys.find(SDLK_RSHIFT) != this->pressedKeys.cend())
                                                       this->focusPreviousElement();
                                                   else this->focusNextElement();
                                               }
                                               const ui::event::KeyEvent event =
                                                   ui::event::KeyEvent{ui::event::GuiEventType::EVENT_KEY_UP, sdlEvent->key.scancode,
                                                                       sdlEvent->key.key, sdlEvent->key.mod};
                                               this->sendEventToUiRenderNodeElement(&event, focusedElement);
                                           }});
        registeredSdlEventHandlers.insert({SDL_EVENT_TEXT_INPUT, [this](const SDL_Event *sdlEvent) {
                                               const ui::event::TextInputEvent event =
                                                   ui::event::TextInputEvent{ui::event::GuiEventType::EVENT_TEXT_INPUT, sdlEvent->text.text};
                                               this->sendEventToUiRenderNodeElement(&event, focusedElement);
                                           }});
    }

    UiManager::~UiManager() {
        delete rootRenderNode;
        SDL_DestroyTexture(renderedTexture);
    }

    void UiManager::createRootElement() {
        UiElement *rootElement = new RootElement();
        rootElement->renderer(renderer);
        rootElement->window(window);
        rootElement->manager(this);
        elementsTree = rootElement;
        rootRenderNode = new ui::render::UiRenderNode(renderer, nullptr, rootElement);
    }

    void UiManager::updateRenderingData() {
        if (!canChangeSize) return;
        int width = 0;
        int height = 0;
        if (!SDL_GetCurrentRenderOutputSize(renderer, &width, &height)) {
            SDL_LogError(SDL_LOG_CATEGORY_ERROR, "UiManager::updateRenderingData: Can't get render size");
        }
        this->clipRect = SDL_Rect{0, 0, width, height};
        renderedTexture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, clipRect.w, clipRect.h);
        if (renderedTexture == nullptr) {
            SDL_LogError(SDL_LOG_CATEGORY_ERROR, "UiManager::updateRenderingData: Can't create a texture for rendering: %s", SDL_GetError());
        }
    }

    void UiManager::addChildToRootElement(AbstractElement *childElement) {
        static_cast<UiElement *>(elementsTree)->addChild(static_cast<UiElement *>(childElement));
    }

    ui::render::UiRenderNode *UiManager::renderNodeOf(AbstractElement *element) {
        if (!element) return nullptr;

        std::list<AbstractElement *> *pathElement = commons::nodeAncestors<AbstractElement>(element);

        pathElement->pop_front(); // no need of root since it has already been checked

        ui::render::UiRenderNode *renderNode = rootRenderNode;
        for (const AbstractElement *pathFragment : *pathElement) {
            renderNode = renderNode->child();
            if (!renderNode) break;
            while (renderNode->baseElement() != pathFragment) {
                renderNode = renderNode->next();
            }
        }

        delete pathElement;

        return renderNode;
    }

    void UiManager::resetInvalidPointersOnNodesDeletion(const ui::render::UiRenderNode *parentNode, bool deleteUpdateElement) {
        if (!parentNode) return;
        if (clickedElement && (parentNode->ancestorOf(clickedElement))) clickedElement = nullptr;
        if (hoveredElement && (parentNode->ancestorOf(hoveredElement))) hoveredElement = nullptr;
        if (focusedElement && (parentNode->ancestorOf(focusedElement))) focusedElement = nullptr;
        if (deleteUpdateElement) {
            elementsToUpdate.deleteIf([this, parentNode](AbstractElement *const &element) { return parentNode->ancestorOf(renderNodeOf(element)); });
        }
    }

    ui::render::UiRenderNode *UiManager::hoveredLeafElement(SDL_Point *coordinates) {
#ifdef DEBUG
        std::clog << "searching hovered leaf element\n";
#endif
        ui::render::UiRenderNode *renderNode = rootRenderNode;
        SDL_Rect rect;
        ui::Pos pos;
        ui::Pos absolutePos = {0, 0};

        while (true) {
            rect = *renderNode->elementClippedRect();
            pos = *renderNode->startCoords();
            rect.x = absolutePos.x + pos.x;
            rect.y = absolutePos.y + pos.y;
#ifdef DEBUG
            std::clog
                << "render node rect: x="
                << rect.x
                << ", y="
                << rect.y
                << ", w="
                << rect.w
                << ", h="
                << rect.h
                << "; "
                << renderNode
                << " (start coords: "
                << pos.x
                << ", "
                << pos.y
                << ")"
                << "\n";
#endif
            if (SDL_PointInRect(coordinates, &rect)) {
#ifdef DEBUG
                std::cerr << "hovered element is " << renderNode << "\n";
#endif
                absolutePos.x += pos.x;
                absolutePos.y += pos.y;
                if (!renderNode->child()) return renderNode;
                renderNode = renderNode->child();
            }
            else {
                if (!renderNode->next()) return renderNode->parent() ? renderNode->parent() : renderNode;
                renderNode = renderNode->next();
            }
        }
    }

    void UiManager::sendEventToUiRenderNodeElement(const event::Event *event, ui::render::UiRenderNode *leafNode) {
        if (leafNode != nullptr) {
            sendEventToElementAndAncestors(event, leafNode->baseElement());
        }
    }

    void UiManager::processMouseEvent(const SDL_Event *sdlEvent) { // TODO: split into different functions for each mouse event
        if (elementsTree == nullptr || !windowFocused) return;
        float x, y;
        SDL_MouseButtonFlags mouseFlags = SDL_GetMouseState(&x, &y);
        SDL_Point mousePos = SDL_Point{static_cast<int>(x), static_cast<int>(y)};

        ui::render::UiRenderNode *hoveredRenderNode = hoveredLeafElement(&mousePos);
#ifdef DEBUG
        std::clog
            << "mouse pos: ("
            << mousePos.x
            << ", "
            << mousePos.y
            << "), hovered leaf render node: "
            << hoveredRenderNode->debugValue()
            << "; element: "
            << hoveredRenderNode->baseElement()->debugValue()
            << "\n";
#endif

        const ui::Pos *startCoords = hoveredRenderNode->startCoords();

        const ui::FPos relativeCoordinates = {static_cast<float>(mousePos.x - startCoords->x), static_cast<float>(mousePos.y - startCoords->y)};

        if (sdlEvent->type == SDL_EVENT_MOUSE_MOTION && hoveredElement) {
            const ui::event::MouseMotionEvent event =
                ui::event::MouseMotionEvent{ui::event::GuiEventType::EVENT_MOUSE_MOTION, relativeCoordinates.x, relativeCoordinates.y, mouseFlags};
            sendEventToElementAndAncestors(&event, hoveredElement->baseElement());
        }

        // send events to elements and update clicked/hovered/focused pointers
        if (mouseFlags) {
            if (!clicked && !clickedElement) {
                clickedElement = hoveredRenderNode;
                clicked = true;
                if (focusedElement) {
                    const ui::event::FocusEvent event = ui::event::FocusEvent(ui::event::GuiEventType::EVENT_FOCUS_LOST);
                    setElementsModifierState("focused", focusedElement->baseElement(), false, &event);
                }
                focusedElement = clickedElement;
                if (focusedElement) {
                    const ui::event::FocusEvent event = ui::event::FocusEvent(ui::event::GuiEventType::EVENT_FOCUS_GAINED);
                    setElementsModifierState("focused", focusedElement->baseElement(), true, &event);
                }
                if (clickedElement) {
                    ui::render::UiRenderNode *element = clickedElement;
                    while (element != nullptr) {
                        const ui::event::MouseEvent event =
                            ui::event::MouseEvent{ui::event::GuiEventType::EVENT_MOUSE_BUTTON_DOWN, relativeCoordinates.x - element->startCoords()->x,
                                                  relativeCoordinates.y - element->startCoords()->y, sdlEvent->button.button};
                        setElementsModifierState("clicked", element->baseElement(), true, &event);
                        element = element->parent();
                    }
                }
            }
        }
        else {
            clicked = false;
            if (clickedElement) {
                const ui::event::MouseEvent event =
                    ui::event::MouseEvent{ui::event::GuiEventType::EVENT_MOUSE_BUTTON_UP, 0, 0, sdlEvent->button.button};
                setElementsModifierState("clicked", clickedElement->baseElement(), false, &event);
                clickedElement = nullptr;
            }
        }
        if (hoveredElement != hoveredRenderNode) {
            if (hoveredElement) {
                const ui::event::MouseEvent event = ui::event::MouseEvent{ui::event::GuiEventType::EVENT_UNHOVER, 0, 0, 0};
                setElementsModifierState("hovered", hoveredElement->baseElement(), false, &event);
            }
            if (hoveredRenderNode) {
                const ui::event::MouseEvent event = ui::event::MouseEvent{ui::event::GuiEventType::EVENT_HOVER, relativeCoordinates.x,
                                                                          relativeCoordinates.y, sdlEvent->button.button};
                setElementsModifierState("hovered", hoveredRenderNode->baseElement(), true, &event);
            }
            hoveredElement = hoveredRenderNode;
        }
    }

    void UiManager::elementEvent(event::ElementEvent event, AbstractElement *caller) {
        AbstractManager::elementEvent(event, caller);
        switch (event) {
        case event::ElementEvent::REMOVE_CHILDS: {
            ui::render::UiRenderNode *node = renderNodeOf(caller);
            resetInvalidPointersOnNodesDeletion(node);
            if (node) {
                delete node->child();
                node->removeChildren(); // TODO: remove only concerned child
            }
            needUpdate(elementsTree);
            break;
        }
        case event::ElementEvent::ADD_CHILD:
            needUpdate(elementsTree);
            break;
        default:
            break;
        }
    }

    void UiManager::prepareRenderNodes(UiElement *rootElement, ui::render::UiRenderNode *rootRenderNode,
                                       std::list<ui::render::UiRenderNode *> *nodesToRender) {
        UiElement *currentElement = rootElement;
        ui::render::UiRenderNode *currentRenderNode;
        while (currentElement) {
            currentRenderNode = new ui::render::UiRenderNode(renderer, rootRenderNode, currentElement);
            rootRenderNode->addChild(currentRenderNode);
            nodesToRender->push_back(currentRenderNode);
            prepareRenderNodes(static_cast<UiElement *>(currentElement->child()), currentRenderNode, nodesToRender);
            currentElement = static_cast<UiElement *>(currentElement->next());
        }
    }

    void UiManager::computeNodesRelativeLayout(ui::render::UiRenderNode *node, const ui::Size *size) {
        ui::render::UiRenderNode *currentNode = node;
        while (currentNode) {
            currentNode->computeRelativeLayout(size);
            currentNode = currentNode->next();
        }
    }

    void UiManager::computeNodesFinalLayout(ui::render::UiRenderNode *node, const SDL_Rect *rootClipRect) {
        if (!node) return;
        if (!rootClipRect) node->computeFinalLayout();
        else node->computeFinalLayout(rootClipRect, true);
    }

#ifdef DEBUG_DEBUG
    int nbParents(const ui::render::UiRenderNode *node) {
        int nb = 0;
        while (node->parent() != nullptr) {
            nb++;
            node = node->parent();
        }

        return nb;
    }

    void nTabs(int nb) {
        for (; nb > 0; nb--) {
            std::clog << "\t";
        }
    }
#endif

    std::list<ui::render::UiRenderNode *> *UiManager::updateModifiedElements(std::set<AbstractElement *> *currentElementsToUpdate) {
#ifdef DEBUG
        std::clog << "hovered element: " << hoveredElement << "\n";
        std::clog << "clicked element: " << clickedElement << "\n";
        std::clog << "focused element: " << focusedElement << "\n";
#endif
#ifdef DEBUG_DEBUG
        std::clog << "ui_elements\n";
        elementsTree->debugDisplay();
        std::clog << "render_nodes\n";
        rootRenderNode->debugDisplay();
#endif
        std::list<ui::render::UiRenderNode *> *elementsToRender = new std::list<ui::render::UiRenderNode *>();

        UiElement *hoveredUiElement = hoveredElement ? hoveredElement->baseElement() : nullptr;
        UiElement *clickedUiElement = clickedElement ? clickedElement->baseElement() : nullptr;
        UiElement *focusedUiElement = focusedElement ? focusedElement->baseElement() : nullptr;
        for (AbstractElement *elementToUpdate : *currentElementsToUpdate) {
            ui::render::UiRenderNode *renderNode = renderNodeOf(elementToUpdate);
#ifdef DEBUG
            std::clog << "node to refresh: " << renderNode << "\n";
#endif
            if (!renderNode) continue;
            delete renderNode->child();
            renderNode->removeChildren();
#ifdef DEBUG_DEBUG
            std::clog << "render_nodes after removing\n";
            rootRenderNode->debugDisplay();
#endif
            prepareRenderNodes(static_cast<UiElement *>(elementToUpdate->child()), renderNode, elementsToRender);
            elementsToRender->push_back(renderNode);
#ifdef DEBUG_DEBUG
            std::clog << "render_nodes after preparation\n";
            rootRenderNode->debugDisplay();
#endif
        }
        rootRenderNode->initBeforeLayoutComputing();
        hoveredElement = renderNodeOf(hoveredUiElement);
        clickedElement = renderNodeOf(clickedUiElement);
        focusedElement = renderNodeOf(focusedUiElement);
#ifdef DEBUG
        std::clog << "hovered element after update: " << hoveredElement << "\n";
        std::clog << "clicked element after update: " << clickedElement << "\n";
        std::clog << "focused element after update: " << focusedElement << "\n";
#endif

        return elementsToRender;
    }

    void UiManager::computeElementLayout(ui::render::UiRenderNode *nodeToRender, ui::render::UiRenderNode *firstCommonAncestor) {
        const ui::Size elementSize = ui::Size(nodeToRender->elementRect());
        ui::render::UiRenderNode *parent = nodeToRender->parent();

        while (nodeToRender != firstCommonAncestor) {
#ifdef DEBUG_DEBUG
            nTabs(nbParents(nodeToRender));
            std::clog << "node to render: " << nodeToRender->debugValue() << "\n";
#endif
            nodeToRender->computeSelfAndChildrenLayout();
            ui::Size size = ui::Size{clipRect.w, clipRect.h};
            const SDL_Rect *rect = &clipRect;
            if (parent) {
#ifdef DEBUG_DEBUG
                nTabs(nbParents(parent));
                std::cerr << "parent: " << parent->debugValue() << "\n";
#endif
                rect = parent->elementRect();
                size = ui::Size{rect->w, rect->h};
            }
            computeNodesRelativeLayout(nodeToRender, &size);
            computeNodesFinalLayout(nodeToRender, rect);
            nodeToRender->restoreAfterLayoutComputing();

#ifdef DEBUG_DEBUG
            nTabs(nbParents(nodeToRender));
            std::clog << "after render: " << nodeToRender->debugValue() << "\n";
#endif
            if (!parent || elementSize == ui::Size(nodeToRender->elementRect())) break;

            std::cerr << "computing parent layout\n";
            nodeToRender = parent;
            parent = nodeToRender->parent();
        }
    }

    void UiManager::createRenderedTexture(std::list<ui::render::UiRenderNode *> *nodesToRender, ui::render::UiRenderNode *firstCommonAncestor) {
        for (ui::render::UiRenderNode *nodeToRender : *nodesToRender) {
            std::clog << "rendering node " << nodeToRender << "\n";
            nodeToRender->createTexture();
        }

        while (firstCommonAncestor) {
            firstCommonAncestor->createTexture();
            firstCommonAncestor = firstCommonAncestor->parent();
        }

        SDL_SetRenderTarget(renderer, renderedTexture);
        rootRenderNode->render();
        SDL_SetRenderTarget(renderer, nullptr);
    }

    ui::render::UiRenderNode *UiManager::findCommonAncestor(std::list<ui::render::UiRenderNode *> *nodes) {
        if (nodes->empty()) return nullptr;

        std::list<ui::render::UiRenderNode *>::const_iterator nodesIt = nodes->cbegin();

        std::list<ui::render::UiRenderNode *> *commonPath = commons::nodeAncestors<ui::render::UiRenderNode>(*nodesIt);
        nodesIt++;

        while (nodesIt != nodes->cend()) {
            std::list<ui::render::UiRenderNode *> *nodePath = commons::nodeAncestors<ui::render::UiRenderNode>(*nodesIt);

            std::list<ui::render::UiRenderNode *>::iterator commonPathIt = commonPath->begin();
            std::list<ui::render::UiRenderNode *>::iterator nodePathIt = nodePath->begin();

            while (commonPathIt != commonPath->end() && nodePathIt != nodePath->end()) {
                if (*commonPathIt != *nodePathIt) {
                    commonPath->erase(commonPathIt, commonPath->end());
                    break;
                };
                commonPathIt++;
                nodePathIt++;
            }

            delete nodePath;

            nodesIt++;
        }

        ui::render::UiRenderNode *commonAncestor = commonPath->back();
        delete commonPath;
        return commonAncestor;
    }

    void UiManager::renderElements(bool clear) const {
#ifdef DEBUG
        std::cerr << "---------- STARTING RENDERING ----------\n";
#endif
        if (renderedTexture != nullptr) {
            SDL_RenderTexture(renderer, renderedTexture, nullptr, nullptr);
        }
        SDL_RenderPresent(renderer);
#ifdef DEBUG
        std::cerr << "---------- RENDERING DONE ----------\n";
#endif
    }

    void UiManager::update(std::set<AbstractElement *> *currentElementsToUpdate) {
#ifdef DEBUG
        std::cerr << "---------- STARTING UPDATE ----------\n";
#endif
        std::set<AbstractElement *> elementsToUpdate = std::set<AbstractElement *>();
        for (AbstractElement *element : *currentElementsToUpdate) {
            bool shouldKeep = true;
            for (const AbstractElement *otherElement : *currentElementsToUpdate) {
                if (element != otherElement && otherElement->ancestorOf(element)) {
                    shouldKeep = false;
                    break;
                }
            }
            std::cerr << "keep " << element << "? " << shouldKeep << "\n";
            if (shouldKeep) elementsToUpdate.insert(element);
        }

        std::cerr << elementsToUpdate.size() << " elements to update\n";

        AbstractManager::update(&elementsToUpdate);
        std::list<ui::render::UiRenderNode *> *nodesToRender = updateModifiedElements(&elementsToUpdate);
        std::cerr << nodesToRender->size() << " elements to render\n";

        // Sort so deepest element are rendered first, so other elements reuse the computed values
        nodesToRender->sort([](ui::render::UiRenderNode *first, ui::render::UiRenderNode *second) {
            return commons::nodeAncestors(first)->size() > commons::nodeAncestors(second)->size();
        });

        delete currentElementsToUpdate;

#ifdef DEBUG
        std::cerr << "---------- COMPUTE LAYOUTS ----------\n";
#endif
        ui::render::UiRenderNode *firstCommonAncestor = findCommonAncestor(nodesToRender);
        std::cerr << "first common ancestor " << firstCommonAncestor << "; root? " << (firstCommonAncestor == rootRenderNode) << "\n";

        for (ui::render::UiRenderNode *nodeToRender : *nodesToRender) {
            nodeToRender->setDirty();
            computeElementLayout(nodeToRender, firstCommonAncestor);
        }
        firstCommonAncestor->setDirty();
        computeElementLayout(firstCommonAncestor, nullptr);

#ifdef DEBUG
        std::cerr << "---------- CREATE TEXTURES ----------\n";
#endif
        // TODO: reverse iterator
        nodesToRender->sort([](ui::render::UiRenderNode *first, ui::render::UiRenderNode *second) {
            return commons::nodeAncestors(first)->size() < commons::nodeAncestors(second)->size();
        });
        createRenderedTexture(nodesToRender, firstCommonAncestor);
        delete nodesToRender;
#ifdef DEBUG
        std::cerr << "---------- UPDATE DONE ----------\n";
#endif
    }

    void UiManager::windowFocusGained() { this->windowFocused = true; }

    void UiManager::windowFocusLost() {
        this->windowFocused = false;
        if (focusedElement) {
            const ui::event::FocusEvent event = ui::event::FocusEvent(ui::event::GuiEventType::EVENT_FOCUS_LOST);
            setElementsModifierState("focused", focusedElement->baseElement(), false, &event);
            focusedElement = nullptr;
        }
        if (clickedElement) {
            const ui::event::MouseEvent event = ui::event::MouseEvent(ui::event::GuiEventType::EVENT_MOUSE_BUTTON_UP, 0, 0, 0);
            setElementsModifierState("clicked", clickedElement->baseElement(), false, &event);
            clickedElement = nullptr;
        }
        if (hoveredElement) {
            const ui::event::MouseEvent event = ui::event::MouseEvent(ui::event::GuiEventType::EVENT_UNHOVER, 0, 0, 0);
            setElementsModifierState("hovered", hoveredElement->baseElement(), false, &event);
            hoveredElement = nullptr;
        }
#ifdef DEBUG
        std::clog << "window focus lost, removed events\n";
#endif
    }

    void UiManager::refreshAll() {
        updateRenderingData();
        needUpdate(elementsTree);
    }

    void UiManager::focusNextElement() {
        if (focusedElement) {
            const ui::event::FocusEvent event = ui::event::FocusEvent(ui::event::GuiEventType::EVENT_FOCUS_LOST);
            setElementsModifierState("focused", focusedElement->baseElement(), false, &event);
        }

        ui::render::UiRenderNode *currentElement = focusedElement;
        while (currentElement != nullptr && currentElement->next() == nullptr) {
            currentElement = currentElement->parent();
        }
        if (currentElement == nullptr) currentElement = rootRenderNode;
        else currentElement = currentElement->next();

        while (currentElement->child() != nullptr) {
            currentElement = currentElement->child();
        }
        focusedElement = currentElement;

        const ui::event::FocusEvent event = ui::event::FocusEvent(ui::event::GuiEventType::EVENT_FOCUS_GAINED);
        setElementsModifierState("focused", focusedElement->baseElement(), true, &event);
    }

    void UiManager::focusPreviousElement() {
        if (focusedElement) {
            const ui::event::FocusEvent event = ui::event::FocusEvent(ui::event::GuiEventType::EVENT_FOCUS_LOST);
            setElementsModifierState("focused", focusedElement->baseElement(), false, &event);
        }

        ui::render::UiRenderNode *currentElement = focusedElement;

        while (currentElement != nullptr && currentElement->parent() != nullptr && currentElement->parent()->child() == currentElement) {
            currentElement = currentElement->parent();
        }

        if (currentElement == nullptr) currentElement = rootRenderNode;
        else if (currentElement->parent() != nullptr) {
            ui::render::UiRenderNode *parentChildElement = currentElement->parent()->child();
            while (parentChildElement != nullptr) {
                if (parentChildElement->next() == currentElement) {
                    currentElement = parentChildElement;
                    break;
                }
                parentChildElement = parentChildElement->next();
            }
        }

        while (currentElement->child() != nullptr) {
            currentElement = currentElement->getLastChild();
        }
        focusedElement = currentElement;

        const ui::event::FocusEvent event = ui::event::FocusEvent(ui::event::GuiEventType::EVENT_FOCUS_GAINED);
        setElementsModifierState("focused", focusedElement->baseElement(), true, &event);
    }

    void UiManager::processEvent(const SDL_Event *sdlEvent) {
        // TODO: elements should be able to stop the propagation of some events (for example scroll (canvas))
        std::map<Uint32, EventHandler>::const_iterator it = registeredSdlEventHandlers.find(sdlEvent->type);
        if (it != registeredSdlEventHandlers.cend()) it->second(sdlEvent);
    }

    void UiManager::scroll(int x, int y) {
        ui::render::UiRenderNode *element = hoveredElement;
        while (element) {
            if (element->scroll(x, -y)) {
                needUpdate(element->baseElement());
                return;
            }
            element = element->parent();
        }
    }
} // namespace gui::element::manager
