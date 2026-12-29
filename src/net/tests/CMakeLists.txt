pp_apps_add_test(apps_net_tests
    account_rule_test.cpp
    admin_operations_test.cpp
    token_operations_test.cpp
    fee_operations_test.cpp
    wallet_chain_test.cpp
    wallet_book_test.cpp
    transfer_facts_test.cpp
    LIBS apps_net)

# The Verifier against pp-ledger's in-process test chain: real signed tips and proofs.
pp_apps_add_test(apps_verifier_tests
    verifier_test.cpp
    LIBS apps_net pp_ledger_test_chain)
