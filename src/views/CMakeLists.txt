# apps_views: what each screen shows (a plain struct), the actions its view gives back, and the binding of both to
# its view under assets/views. pp-cpp-ui only: no ledger, network or screen code. A screen fills its view's struct
# and answers its actions.
add_library(apps_views STATIC
    AccountParts.cpp
    AccountParts.h
    AccountsView.cpp
    AccountsView.h
    AccountView.cpp
    AccountView.h
    NetworkView.cpp
    NetworkView.h
    ReceiveView.cpp
    ReceiveView.h
    ReviewView.cpp
    ReviewView.h
)
target_include_directories(apps_views PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(apps_views PUBLIC pp_ui)
pp_apps_apply_warnings(apps_views)
