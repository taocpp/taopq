// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/conversion_diagnostics.hpp>
#include <tao/pq/sql_diagnostics.hpp>

#include <tao/pq/exception.hpp>

#include "utils/macros.hpp"

#include <concepts>
#include <iostream>
#include <limits>
#include <memory>
#include <source_location>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <typeinfo>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/connection.hpp>
#include <tao/pq/transaction.hpp>

namespace
{
   using namespace tao::pq;

   static_assert( std::derived_from< connection_error, error > );
   static_assert( !std::derived_from< connection_error, sql_error > );
   static_assert( std::derived_from< connection_exception, sql_error > );
   static_assert( !std::derived_from< connection_exception, connection_error > );
   static_assert( !std::constructible_from< connection_exception, const char* > );

   static_assert( std::is_aggregate_v< sql_diagnostics > );
   static_assert( std::is_aggregate_v< conversion_diagnostics > );
   static_assert( std::is_nothrow_move_constructible_v< conversion_error > );
   static_assert( std::is_nothrow_move_constructible_v< sql_diagnostics > );
   static_assert( std::is_nothrow_move_constructible_v< unique_violation > );

   static_assert( std::same_as< decltype( std::declval< const error& >().location() ), std::source_location > );
   static_assert( noexcept( std::declval< const error& >().location() ) );

   void check_location()
   {
      const auto here = std::source_location::current();
      const error base( "base" );
      TEST_ASSERT( base.location().line() == ( here.line() + 1 ) );
      TEST_ASSERT( std::string_view( base.location().file_name() ) == here.file_name() );

      const conversion_error derived( std::string( "conversion" ) );
      TEST_ASSERT( derived.location().line() == ( __LINE__ - 1 ) );
      TEST_ASSERT( std::string_view( derived.location().function_name() ) == here.function_name() );
      TEST_ASSERT( !derived.diagnostics.row && !derived.diagnostics.column && !derived.diagnostics.column_name );
      TEST_ASSERT( derived.diagnostics.array_indices.empty() );
      static_assert( requires { conversion_error( "conversion", {} ); } );

      const connection_error forwarded( "connection", here );
      TEST_ASSERT( forwarded.location().line() == here.line() );
      try {
         try {
            throw unique_violation( "duplicate", "23505", {}, here );
         }
         catch( const sql_error& ) {
            throw;
         }
      }
      catch( const error& e ) {
         TEST_ASSERT( e.location().line() == here.line() );
         TEST_ASSERT( std::string_view( e.what() ) == "duplicate" );
      }
   }

   void check_diagnostics()
   {
      const unique_violation original( "test", "23505" );
      TEST_ASSERT( original.location().line() == ( __LINE__ - 1 ) );
      TEST_ASSERT( !original.diagnostics.constraint_name );
      TEST_ASSERT( !original.diagnostics.message_primary );
      TEST_ASSERT( !original.diagnostics.statement_position );

      sql_diagnostics fields{ .detail = "", .statement_position = 3, .constraint_name = "users_email_key" };
      const unique_violation annotated( "test", "23505", fields );
      TEST_ASSERT( annotated.location().line() == ( __LINE__ - 1 ) );
      fields.constraint_name.reset();
      TEST_ASSERT( annotated.diagnostics.constraint_name == "users_email_key" );
      TEST_ASSERT( annotated.diagnostics.detail == "" );
      TEST_ASSERT( annotated.diagnostics.statement_position == 3 );

      auto copy = annotated;
      copy.diagnostics.detail = std::string( 256, 'x' );
      const auto moved = std::move( copy );
      TEST_ASSERT( moved.location().line() == annotated.location().line() );
      TEST_ASSERT( moved.sqlstate == "23505" );
      TEST_ASSERT( std::string_view( moved.what() ) == "test" );
      TEST_ASSERT( moved.diagnostics.detail == std::string( 256, 'x' ) );
      TEST_ASSERT( annotated.diagnostics.detail == "" );

      auto snapshot = moved.diagnostics;
      const unique_violation from_snapshot( "test", "23505", std::move( snapshot ) );
      TEST_ASSERT( from_snapshot.diagnostics.detail == moved.diagnostics.detail );
      TEST_ASSERT( from_snapshot.diagnostics.statement_position == 3 );

      const unique_violation manual( "test", "23505", { .constraint_name = "users_email_key" } );
      TEST_ASSERT( manual.diagnostics.constraint_name == "users_email_key" );
      TEST_ASSERT( !manual.diagnostics.detail );

      TEST_ASSERT( !internal::diagnostic_number( nullptr ) );
      for( const auto* invalid : { "", "0", "-1", "+1", " 1", "1 ", "1x" } ) {
         TEST_ASSERT( !internal::diagnostic_number( invalid ) );
      }
      TEST_ASSERT( internal::diagnostic_number( "1" ) == 1 );
      const auto limit = std::numeric_limits< std::size_t >::max();
      const auto digits = std::to_string( limit );
      TEST_ASSERT( internal::diagnostic_number( digits.c_str() ) == limit );
      TEST_ASSERT( !internal::diagnostic_number( ( digits + "0" ).c_str() ) );
   }

   void check_dispatch( const std::string_view state, const std::type_info& expected )
   {
      std::source_location site;
      try {
         sql_diagnostics fields;
         fields.hint = "test hint";
         site = std::source_location::current();
         internal::throw_sqlstate( "test message", state, std::move( fields ) );
      }
      catch( const sql_error& e ) {
         TEST_ASSERT( e.location().line() == ( site.line() + 1 ) );
         TEST_ASSERT( std::string_view( e.location().file_name() ) == site.file_name() );
         if( ( typeid( e ) != expected ) || ( e.sqlstate != state ) || ( e.diagnostics.hint != "test hint" ) || ( std::string_view( e.what() ) != "test message" ) ) {
            std::cerr << "SQLSTATE " << state << " expected " << expected.name()
                      << ", got " << typeid( e ).name() << " (" << e.sqlstate << ") " << e.what() << '\n';
            TEST_FAILED;
         }
      }
   }

   template< typename Exception, typename Base = sql_error >
   void check_state( const std::string_view state )
   {
      static_assert( std::derived_from< Exception, Base > );
      check_dispatch( state, typeid( Exception ) );
   }

   void check_no_state( const auto& operation, const std::string_view message )
   {
      try {
         operation();
         TEST_FAILED;
      }
      catch( const error& e ) {
         TEST_ASSERT( typeid( e ) == typeid( error ) );
         TEST_ASSERT( e.what() == message );
         TEST_ASSERT( std::string_view( e.location().file_name() ).ends_with( "sqlstate.cpp" ) );
      }
   }
}  // namespace

auto main() -> int
{
   TEST_ASSERT( internal::libpq_error_message( "op()", nullptr ) == "op() failed: no diagnostic available" );
   TEST_ASSERT( internal::libpq_error_message( "op()", "" ) == "op() failed: no diagnostic available" );
   TEST_ASSERT( internal::libpq_error_message( "op()", "detail\n" ) == "op() failed: detail\n" );
   check_location();
   check_diagnostics();

   // libpq rejects this connection string before contacting a server.
   try {
      std::ignore = connection::create( "=" );
      TEST_FAILED;
   }
   catch( const connection_error& e ) {
      TEST_ASSERT( !std::string_view( e.what() ).empty() );
   }

   // PostgreSQL 17-19 Appendix A, plus legacy class 72. Each ZZZ suffix
   // checks dispatch for an unknown condition within a known class.

   check_state< success >( "00ZZZ" );
   check_state< success >( "00000" );

   check_state< warning >( "01ZZZ" );
   check_state< warning >( "01000" );
   check_state< null_value_eliminated_in_set_function, warning >( "01003" );
   check_state< string_data_right_truncation< warning >, warning >( "01004" );
   check_state< privilege_not_revoked, warning >( "01006" );
   check_state< privilege_not_granted, warning >( "01007" );
   check_state< implicit_zero_bit_padding, warning >( "01008" );
   check_state< dynamic_result_sets_returned, warning >( "0100C" );
   check_state< deprecated_feature, warning >( "01P01" );

   check_state< no_data >( "02ZZZ" );
   check_state< no_data >( "02000" );
   check_state< no_additional_dynamic_result_sets_returned, no_data >( "02001" );

   check_state< sql_statement_not_yet_complete >( "03ZZZ" );
   check_state< sql_statement_not_yet_complete >( "03000" );

   check_state< connection_exception >( "08ZZZ" );
   check_state< connection_exception >( "08000" );
   check_state< sqlclient_unable_to_establish_sqlconnection, connection_exception >( "08001" );
   check_state< connection_does_not_exist, connection_exception >( "08003" );
   check_state< sqlserver_rejected_establishment_of_sqlconnection, connection_exception >( "08004" );
   check_state< connection_failure, connection_exception >( "08006" );
   check_state< transaction_resolution_unknown, connection_exception >( "08007" );
   check_state< protocol_violation, connection_exception >( "08P01" );

   check_state< triggered_action_exception >( "09ZZZ" );
   check_state< triggered_action_exception >( "09000" );

   check_state< feature_not_supported >( "0AZZZ" );
   check_state< feature_not_supported >( "0A000" );

   check_state< invalid_transaction_initiation >( "0BZZZ" );
   check_state< invalid_transaction_initiation >( "0B000" );

   check_state< locator_exception >( "0FZZZ" );
   check_state< locator_exception >( "0F000" );
   check_state< invalid_locator_specification, locator_exception >( "0F001" );

   check_state< invalid_grantor >( "0LZZZ" );
   check_state< invalid_grantor >( "0L000" );
   check_state< invalid_grant_operation, invalid_grantor >( "0LP01" );

   check_state< invalid_role_specification >( "0PZZZ" );
   check_state< invalid_role_specification >( "0P000" );

   check_state< diagnostics_exception >( "0ZZZZ" );
   check_state< diagnostics_exception >( "0Z000" );
   check_state< stacked_diagnostics_accessed_without_active_handler, diagnostics_exception >( "0Z002" );

   check_state< xquery_error >( "10ZZZ" );
   check_state< invalid_argument_for_xquery, xquery_error >( "10608" );

   check_state< case_not_found >( "20ZZZ" );
   check_state< case_not_found >( "20000" );

   check_state< cardinality_violation >( "21ZZZ" );
   check_state< cardinality_violation >( "21000" );

   check_state< data_exception >( "22ZZZ" );
   check_state< data_exception >( "22000" );
   check_state< array_subscript_error, data_exception >( "2202E" );
   check_state< character_not_in_repertoire, data_exception >( "22021" );
   check_state< datetime_field_overflow, data_exception >( "22008" );
   check_state< division_by_zero, data_exception >( "22012" );
   check_state< error_in_assignment, data_exception >( "22005" );
   check_state< escape_character_conflict, data_exception >( "2200B" );
   check_state< indicator_overflow, data_exception >( "22022" );
   check_state< interval_field_overflow, data_exception >( "22015" );
   check_state< invalid_argument_for_logarithm, data_exception >( "2201E" );
   check_state< invalid_argument_for_ntile_function, data_exception >( "22014" );
   check_state< invalid_argument_for_nth_value_function, data_exception >( "22016" );
   check_state< invalid_argument_for_power_function, data_exception >( "2201F" );
   check_state< invalid_argument_for_width_bucket_function, data_exception >( "2201G" );
   check_state< invalid_character_value_for_cast, data_exception >( "22018" );
   check_state< invalid_datetime_format, data_exception >( "22007" );
   check_state< invalid_escape_character, data_exception >( "22019" );
   check_state< invalid_escape_octet, data_exception >( "2200D" );
   check_state< invalid_escape_sequence, data_exception >( "22025" );
   check_state< nonstandard_use_of_escape_character, data_exception >( "22P06" );
   check_state< datum_version_mismatch, data_exception >( "22P07" );
   check_state< invalid_indicator_parameter_value, data_exception >( "22010" );
   check_state< invalid_parameter_value, data_exception >( "22023" );
   check_state< invalid_preceding_or_following_size, data_exception >( "22013" );
   check_state< invalid_regular_expression, data_exception >( "2201B" );
   check_state< invalid_row_count_in_limit_clause, data_exception >( "2201W" );
   check_state< invalid_row_count_in_result_offset_clause, data_exception >( "2201X" );
   check_state< invalid_tablesample_argument, data_exception >( "2202H" );
   check_state< invalid_tablesample_repeat, data_exception >( "2202G" );
   check_state< invalid_time_zone_displacement_value, data_exception >( "22009" );
   check_state< invalid_use_of_escape_character, data_exception >( "2200C" );
   check_state< most_specific_type_mismatch, data_exception >( "2200G" );
   check_state< null_value_not_allowed, data_exception >( "22004" );
   check_state< null_value_no_indicator_parameter, data_exception >( "22002" );
   check_state< numeric_value_out_of_range, data_exception >( "22003" );
   check_state< sequence_generator_limit_exceeded, data_exception >( "2200H" );
   check_state< string_data_length_mismatch, data_exception >( "22026" );
   check_state< string_data_right_truncation< data_exception >, data_exception >( "22001" );
   check_state< substring_error, data_exception >( "22011" );
   check_state< trim_error, data_exception >( "22027" );
   check_state< unterminated_c_string, data_exception >( "22024" );
   check_state< zero_length_character_string, data_exception >( "2200F" );
   check_state< floating_point_exception, data_exception >( "22P01" );
   check_state< invalid_text_representation, data_exception >( "22P02" );
   check_state< invalid_binary_representation, data_exception >( "22P03" );
   check_state< bad_copy_file_format, data_exception >( "22P04" );
   check_state< untranslatable_character, data_exception >( "22P05" );
   check_state< not_an_xml_document, data_exception >( "2200L" );
   check_state< invalid_xml_document, data_exception >( "2200M" );
   check_state< invalid_xml_content, data_exception >( "2200N" );
   check_state< invalid_xml_comment, data_exception >( "2200S" );
   check_state< invalid_xml_processing_instruction, data_exception >( "2200T" );
   check_state< duplicate_json_object_key_value, data_exception >( "22030" );
   check_state< invalid_argument_for_sql_json_datetime_function, data_exception >( "22031" );
   check_state< invalid_json_text, data_exception >( "22032" );
   check_state< invalid_sql_json_subscript, data_exception >( "22033" );
   check_state< more_than_one_sql_json_item, data_exception >( "22034" );
   check_state< no_sql_json_item, data_exception >( "22035" );
   check_state< non_numeric_sql_json_item, data_exception >( "22036" );
   check_state< non_unique_keys_in_a_json_object, data_exception >( "22037" );
   check_state< singleton_sql_json_item_required, data_exception >( "22038" );
   check_state< sql_json_array_not_found, data_exception >( "22039" );
   check_state< sql_json_member_not_found, data_exception >( "2203A" );
   check_state< sql_json_number_not_found, data_exception >( "2203B" );
   check_state< sql_json_object_not_found, data_exception >( "2203C" );
   check_state< too_many_json_array_elements, data_exception >( "2203D" );
   check_state< too_many_json_object_members, data_exception >( "2203E" );
   check_state< sql_json_scalar_required, data_exception >( "2203F" );
   check_state< sql_json_item_cannot_be_cast_to_target_type, data_exception >( "2203G" );

   check_state< integrity_constraint_violation >( "23ZZZ" );
   check_state< integrity_constraint_violation >( "23000" );
   check_state< restrict_violation, integrity_constraint_violation >( "23001" );
   check_state< not_null_violation, integrity_constraint_violation >( "23502" );
   check_state< foreign_key_violation, integrity_constraint_violation >( "23503" );
   check_state< unique_violation, integrity_constraint_violation >( "23505" );
   check_state< check_violation, integrity_constraint_violation >( "23514" );
   check_state< exclusion_violation, integrity_constraint_violation >( "23P01" );

   check_state< invalid_cursor_state >( "24ZZZ" );
   check_state< invalid_cursor_state >( "24000" );

   check_state< invalid_transaction_state >( "25ZZZ" );
   check_state< invalid_transaction_state >( "25000" );
   check_state< active_sql_transaction, invalid_transaction_state >( "25001" );
   check_state< branch_transaction_already_active, invalid_transaction_state >( "25002" );
   check_state< held_cursor_requires_same_isolation_level, invalid_transaction_state >( "25008" );
   check_state< inappropriate_access_mode_for_branch_transaction, invalid_transaction_state >( "25003" );
   check_state< inappropriate_isolation_level_for_branch_transaction, invalid_transaction_state >( "25004" );
   check_state< no_active_sql_transaction_for_branch_transaction, invalid_transaction_state >( "25005" );
   check_state< read_only_sql_transaction, invalid_transaction_state >( "25006" );
   check_state< schema_and_data_statement_mixing_not_supported, invalid_transaction_state >( "25007" );
   check_state< no_active_sql_transaction, invalid_transaction_state >( "25P01" );
   check_state< in_failed_sql_transaction, invalid_transaction_state >( "25P02" );
   check_state< idle_in_transaction_session_timeout, invalid_transaction_state >( "25P03" );
   check_state< transaction_timeout, invalid_transaction_state >( "25P04" );

   check_state< invalid_sql_statement_name >( "26ZZZ" );
   check_state< invalid_sql_statement_name >( "26000" );

   check_state< triggered_data_change_violation >( "27ZZZ" );
   check_state< triggered_data_change_violation >( "27000" );

   check_state< invalid_authorization_specification >( "28ZZZ" );
   check_state< invalid_authorization_specification >( "28000" );
   check_state< invalid_password, invalid_authorization_specification >( "28P01" );

   check_state< dependent_privilege_descriptors_still_exist >( "2BZZZ" );
   check_state< dependent_privilege_descriptors_still_exist >( "2B000" );
   check_state< dependent_objects_still_exist, dependent_privilege_descriptors_still_exist >( "2BP01" );

   check_state< invalid_transaction_termination >( "2DZZZ" );
   check_state< invalid_transaction_termination >( "2D000" );

   check_state< sql_routine_exception >( "2FZZZ" );
   check_state< sql_routine_exception >( "2F000" );
   check_state< modifying_sql_data_not_permitted< sql_routine_exception >, sql_routine_exception >( "2F002" );
   check_state< prohibited_sql_statement_attempted< sql_routine_exception >, sql_routine_exception >( "2F003" );
   check_state< reading_sql_data_not_permitted< sql_routine_exception >, sql_routine_exception >( "2F004" );
   check_state< function_executed_no_return_statement, sql_routine_exception >( "2F005" );

   check_state< invalid_cursor_name >( "34ZZZ" );
   check_state< invalid_cursor_name >( "34000" );

   check_state< external_routine_exception >( "38ZZZ" );
   check_state< external_routine_exception >( "38000" );
   check_state< containing_sql_not_permitted, external_routine_exception >( "38001" );
   check_state< modifying_sql_data_not_permitted< external_routine_exception >, external_routine_exception >( "38002" );
   check_state< prohibited_sql_statement_attempted< external_routine_exception >, external_routine_exception >( "38003" );
   check_state< reading_sql_data_not_permitted< external_routine_exception >, external_routine_exception >( "38004" );

   check_state< external_routine_invocation_exception >( "39ZZZ" );
   check_state< external_routine_invocation_exception >( "39000" );
   check_state< invalid_sqlstate_returned, external_routine_invocation_exception >( "39001" );
   check_state< external_null_value_not_allowed, external_routine_invocation_exception >( "39004" );
   check_state< trigger_protocol_violated, external_routine_invocation_exception >( "39P01" );
   check_state< srf_protocol_violated, external_routine_invocation_exception >( "39P02" );
   check_state< event_trigger_protocol_violated, external_routine_invocation_exception >( "39P03" );

   check_state< savepoint_exception >( "3BZZZ" );
   check_state< savepoint_exception >( "3B000" );
   check_state< invalid_savepoint_specification, savepoint_exception >( "3B001" );

   check_state< invalid_catalog_name >( "3DZZZ" );
   check_state< invalid_catalog_name >( "3D000" );

   check_state< invalid_schema_name >( "3FZZZ" );
   check_state< invalid_schema_name >( "3F000" );

   check_state< transaction_rollback >( "40ZZZ" );
   check_state< transaction_rollback >( "40000" );
   check_state< serialization_failure, transaction_rollback >( "40001" );
   check_state< transaction_integrity_constraint_violation, transaction_rollback >( "40002" );
   check_state< statement_completion_unknown, transaction_rollback >( "40003" );
   check_state< deadlock_detected, transaction_rollback >( "40P01" );

   check_state< syntax_error_or_access_rule_violation >( "42ZZZ" );
   check_state< syntax_error_or_access_rule_violation >( "42000" );
   check_state< insufficient_privilege, syntax_error_or_access_rule_violation >( "42501" );
   check_state< syntax_error, syntax_error_or_access_rule_violation >( "42601" );
   check_state< invalid_name, syntax_error_or_access_rule_violation >( "42602" );
   check_state< invalid_column_definition, syntax_error_or_access_rule_violation >( "42611" );
   check_state< name_too_long, syntax_error_or_access_rule_violation >( "42622" );
   check_state< duplicate_column, syntax_error_or_access_rule_violation >( "42701" );
   check_state< ambiguous_column, syntax_error_or_access_rule_violation >( "42702" );
   check_state< undefined_column, syntax_error_or_access_rule_violation >( "42703" );
   check_state< undefined_object, syntax_error_or_access_rule_violation >( "42704" );
   check_state< duplicate_object, syntax_error_or_access_rule_violation >( "42710" );
   check_state< duplicate_alias, syntax_error_or_access_rule_violation >( "42712" );
   check_state< duplicate_function, syntax_error_or_access_rule_violation >( "42723" );
   check_state< ambiguous_function, syntax_error_or_access_rule_violation >( "42725" );
   check_state< grouping_error, syntax_error_or_access_rule_violation >( "42803" );
   check_state< datatype_mismatch, syntax_error_or_access_rule_violation >( "42804" );
   check_state< wrong_object_type, syntax_error_or_access_rule_violation >( "42809" );
   check_state< invalid_foreign_key, syntax_error_or_access_rule_violation >( "42830" );
   check_state< cannot_coerce, syntax_error_or_access_rule_violation >( "42846" );
   check_state< undefined_function, syntax_error_or_access_rule_violation >( "42883" );
   check_state< generated_always, syntax_error_or_access_rule_violation >( "428C9" );
   check_state< reserved_name, syntax_error_or_access_rule_violation >( "42939" );
   check_state< undefined_table, syntax_error_or_access_rule_violation >( "42P01" );
   check_state< undefined_parameter, syntax_error_or_access_rule_violation >( "42P02" );
   check_state< duplicate_cursor, syntax_error_or_access_rule_violation >( "42P03" );
   check_state< duplicate_database, syntax_error_or_access_rule_violation >( "42P04" );
   check_state< duplicate_prepared_statement, syntax_error_or_access_rule_violation >( "42P05" );
   check_state< duplicate_schema, syntax_error_or_access_rule_violation >( "42P06" );
   check_state< duplicate_table, syntax_error_or_access_rule_violation >( "42P07" );
   check_state< ambiguous_parameter, syntax_error_or_access_rule_violation >( "42P08" );
   check_state< ambiguous_alias, syntax_error_or_access_rule_violation >( "42P09" );
   check_state< invalid_column_reference, syntax_error_or_access_rule_violation >( "42P10" );
   check_state< invalid_cursor_definition, syntax_error_or_access_rule_violation >( "42P11" );
   check_state< invalid_database_definition, syntax_error_or_access_rule_violation >( "42P12" );
   check_state< invalid_function_definition, syntax_error_or_access_rule_violation >( "42P13" );
   check_state< invalid_prepared_statement_definition, syntax_error_or_access_rule_violation >( "42P14" );
   check_state< invalid_schema_definition, syntax_error_or_access_rule_violation >( "42P15" );
   check_state< invalid_table_definition, syntax_error_or_access_rule_violation >( "42P16" );
   check_state< invalid_object_definition, syntax_error_or_access_rule_violation >( "42P17" );
   check_state< indeterminate_datatype, syntax_error_or_access_rule_violation >( "42P18" );
   check_state< invalid_recursion, syntax_error_or_access_rule_violation >( "42P19" );
   check_state< windowing_error, syntax_error_or_access_rule_violation >( "42P20" );
   check_state< collation_mismatch, syntax_error_or_access_rule_violation >( "42P21" );
   check_state< indeterminate_collation, syntax_error_or_access_rule_violation >( "42P22" );

   check_state< with_check_option_violation >( "44ZZZ" );
   check_state< with_check_option_violation >( "44000" );

   check_state< insufficient_resources >( "53ZZZ" );
   check_state< insufficient_resources >( "53000" );
   check_state< disk_full, insufficient_resources >( "53100" );
   check_state< out_of_memory, insufficient_resources >( "53200" );
   check_state< too_many_connections, insufficient_resources >( "53300" );
   check_state< configuration_limit_exceeded, insufficient_resources >( "53400" );

   check_state< program_limit_exceeded >( "54ZZZ" );
   check_state< program_limit_exceeded >( "54000" );
   check_state< statement_too_complex, program_limit_exceeded >( "54001" );
   check_state< too_many_columns, program_limit_exceeded >( "54011" );
   check_state< too_many_arguments, program_limit_exceeded >( "54023" );

   check_state< object_not_in_prerequisite_state >( "55ZZZ" );
   check_state< object_not_in_prerequisite_state >( "55000" );
   check_state< object_in_use, object_not_in_prerequisite_state >( "55006" );
   check_state< cant_change_runtime_param, object_not_in_prerequisite_state >( "55P02" );
   check_state< lock_not_available, object_not_in_prerequisite_state >( "55P03" );
   check_state< unsafe_new_enum_value_usage, object_not_in_prerequisite_state >( "55P04" );

   check_state< operator_intervention >( "57ZZZ" );
   check_state< operator_intervention >( "57000" );
   check_state< query_canceled, operator_intervention >( "57014" );
   check_state< admin_shutdown, operator_intervention >( "57P01" );
   check_state< crash_shutdown, operator_intervention >( "57P02" );
   check_state< cannot_connect_now, operator_intervention >( "57P03" );
   check_state< database_dropped, operator_intervention >( "57P04" );
   check_state< idle_session_timeout, operator_intervention >( "57P05" );

   check_state< system_error >( "58ZZZ" );
   check_state< system_error >( "58000" );
   check_state< io_error, system_error >( "58030" );
   check_state< undefined_file, system_error >( "58P01" );
   check_state< duplicate_file, system_error >( "58P02" );
   check_state< file_name_too_long, system_error >( "58P03" );

   check_state< snapshot_too_old >( "72ZZZ" );
   check_state< snapshot_too_old >( "72000" );

   check_state< config_file_error >( "F0ZZZ" );
   check_state< config_file_error >( "F0000" );
   check_state< lock_file_exists, config_file_error >( "F0001" );

   check_state< fdw_error >( "HVZZZ" );
   check_state< fdw_error >( "HV000" );
   check_state< fdw_out_of_memory, fdw_error >( "HV001" );
   check_state< fdw_dynamic_parameter_value_needed, fdw_error >( "HV002" );
   check_state< fdw_invalid_data_type, fdw_error >( "HV004" );
   check_state< fdw_column_name_not_found, fdw_error >( "HV005" );
   check_state< fdw_invalid_data_type_descriptors, fdw_error >( "HV006" );
   check_state< fdw_invalid_column_name, fdw_error >( "HV007" );
   check_state< fdw_invalid_column_number, fdw_error >( "HV008" );
   check_state< fdw_invalid_use_of_null_pointer, fdw_error >( "HV009" );
   check_state< fdw_invalid_string_format, fdw_error >( "HV00A" );
   check_state< fdw_invalid_handle, fdw_error >( "HV00B" );
   check_state< fdw_invalid_option_index, fdw_error >( "HV00C" );
   check_state< fdw_invalid_option_name, fdw_error >( "HV00D" );
   check_state< fdw_option_name_not_found, fdw_error >( "HV00J" );
   check_state< fdw_reply_handle, fdw_error >( "HV00K" );
   check_state< fdw_unable_to_create_execution, fdw_error >( "HV00L" );
   check_state< fdw_unable_to_create_reply, fdw_error >( "HV00M" );
   check_state< fdw_unable_to_establish_connection, fdw_error >( "HV00N" );
   check_state< fdw_no_schemas, fdw_error >( "HV00P" );
   check_state< fdw_schema_not_found, fdw_error >( "HV00Q" );
   check_state< fdw_table_not_found, fdw_error >( "HV00R" );
   check_state< fdw_function_sequence_error, fdw_error >( "HV010" );
   check_state< fdw_too_many_handles, fdw_error >( "HV014" );
   check_state< fdw_inconsistent_descriptor_information, fdw_error >( "HV021" );
   check_state< fdw_invalid_attribute_value, fdw_error >( "HV024" );
   check_state< fdw_invalid_string_length_or_buffer_length, fdw_error >( "HV090" );
   check_state< fdw_invalid_descriptor_field_identifier, fdw_error >( "HV091" );

   check_state< plpgsql_error >( "P0ZZZ" );
   check_state< plpgsql_error >( "P0000" );
   check_state< raise_exception, plpgsql_error >( "P0001" );
   check_state< no_data_found, plpgsql_error >( "P0002" );
   check_state< too_many_rows, plpgsql_error >( "P0003" );
   check_state< assert_failure, plpgsql_error >( "P0004" );

   check_state< internal_error >( "XXZZZ" );
   check_state< internal_error >( "XX000" );
   check_state< data_corrupted, internal_error >( "XX001" );
   check_state< index_corrupted, internal_error >( "XX002" );

   check_state< sql_error >( "1ZZZZ" );
   check_state< sql_error >( "ZZZZZ" );

   const std::unique_ptr< PGresult, decltype( &PQclear ) > result( PQmakeEmptyPGresult( nullptr, PGRES_FATAL_ERROR ), &PQclear );
   TEST_ASSERT( result );
   check_no_state( [ & ] { internal::throw_sqlstate( result.get() ); }, PQresultErrorMessage( result.get() ) );
   // Exercise malformed inputs directly. PostgreSQL only emits well-formed codes.
   for( const auto* state : { "", "0", "4000", "400010", "08!00", "23a05", "4000 ", "ZZ_ZZ", "ZZZ\xc3\xa9" } ) {
      TEST_ASSERT( !internal::is_commit_rejection( "ERROR", state ) );
      check_no_state( [ state ] { internal::throw_sqlstate( "test message", state ); }, "test message" );
   }
   check_no_state( [] { internal::throw_sqlstate( "test message", std::string_view( "23\0AB", 5 ) ); }, "test message" );

   TEST_ASSERT( !internal::is_commit_rejection( "ERROR", nullptr ) );
   TEST_ASSERT( !internal::is_commit_rejection( nullptr, "40001" ) );
   TEST_ASSERT( !internal::is_commit_rejection( "FATAL", "40001" ) );
   TEST_ASSERT( !internal::is_commit_rejection( "ERROR", "08ZZZ" ) );
   TEST_ASSERT( !internal::is_commit_rejection( "ERROR", "40003" ) );
   TEST_ASSERT( internal::is_commit_rejection( "ERROR", "40001" ) );
   TEST_ASSERT( internal::is_commit_rejection( "ERROR", "ZZ999" ) );
   return 0;
}
