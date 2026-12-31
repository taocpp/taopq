// Copyright (c) 2021-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/exception.hpp>

#include <charconv>
#include <cstddef>
#include <cstring>
#include <format>
#include <optional>
#include <source_location>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/sql_diagnostics.hpp>

namespace tao::pq
{
   // Passing diagnostics by value can reserve a separate temporary for every throw in the dispatcher.
   sql_error::sql_error( const char* what, const std::string_view in_sqlstate, sql_diagnostics&& in_diagnostics, const std::source_location location )
      : error( what, location ),
        sqlstate( in_sqlstate ),
        diagnostics( std::move( in_diagnostics ) )
   {}

   sql_error::sql_error( const char* what, const std::string_view in_sqlstate, const sql_diagnostics& in_diagnostics, const std::source_location location )
      : error( what, location ),
        sqlstate( in_sqlstate ),
        diagnostics( in_diagnostics )
   {}

}  // namespace tao::pq

namespace tao::pq::internal
{
   auto libpq_error_message( const std::string_view operation, const char* message ) -> std::string
   {
      return std::format( "{} failed: {}", operation, ( message && *message ) ? message : "no diagnostic available" );
   }

   auto is_valid_sqlstate( const std::string_view state ) noexcept -> bool
   {
      return ( state.size() == 5 ) && ( state.find_first_not_of( "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ" ) == std::string_view::npos );
   }

   auto diagnostic_number( const char* value ) noexcept -> std::optional< std::size_t >
   {
      // A malformed diagnostic must not obscure the original SQL error.
      if( value ) {
         const auto* end = value + std::strlen( value );
         std::size_t number;
         const auto [ ptr, ec ] = std::from_chars( value, end, number );
         if( ( ec == std::errc() ) && ( ptr == end ) && ( number != 0 ) ) {
            return number;
         }
      }
      return std::nullopt;
   }

   [[nodiscard]] auto extract_diagnostics( const PGresult* result ) -> sql_diagnostics
   {
      const auto text = [ result ]( const int field ) -> std::optional< std::string > {
         if( const auto* value = PQresultErrorField( result, field ) ) {
            return value;
         }
         return std::nullopt;
      };
      return {
         .severity = text( PG_DIAG_SEVERITY_NONLOCALIZED ),
         .severity_localized = text( PG_DIAG_SEVERITY ),
         .message_primary = text( PG_DIAG_MESSAGE_PRIMARY ),
         .detail = text( PG_DIAG_MESSAGE_DETAIL ),
         .hint = text( PG_DIAG_MESSAGE_HINT ),
         .statement_position = diagnostic_number( PQresultErrorField( result, PG_DIAG_STATEMENT_POSITION ) ),
         .internal_position = diagnostic_number( PQresultErrorField( result, PG_DIAG_INTERNAL_POSITION ) ),
         .internal_query = text( PG_DIAG_INTERNAL_QUERY ),
         .context = text( PG_DIAG_CONTEXT ),
         .schema_name = text( PG_DIAG_SCHEMA_NAME ),
         .table_name = text( PG_DIAG_TABLE_NAME ),
         .column_name = text( PG_DIAG_COLUMN_NAME ),
         .datatype_name = text( PG_DIAG_DATATYPE_NAME ),
         .constraint_name = text( PG_DIAG_CONSTRAINT_NAME ),
         .source_file = text( PG_DIAG_SOURCE_FILE ),
         .source_line = diagnostic_number( PQresultErrorField( result, PG_DIAG_SOURCE_LINE ) ),
         .source_function = text( PG_DIAG_SOURCE_FUNCTION )
      };
   }

   namespace
   {
      [[noreturn]] void dispatch_sqlstate( const char* error_message, const std::string_view sql_state, sql_diagnostics&& diagnostics, const std::source_location location )
      {
         // LCOV_EXCL_START
         switch( sql_state[ 0 ] ) {
            case '0':
               switch( sql_state[ 1 ] ) {
                  case '0':
                     throw success( error_message, sql_state, std::move( diagnostics ), location );

                  case '1':
                     if( sql_state == "01003" ) {
                        throw null_value_eliminated_in_set_function( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "01004" ) {
                        throw string_data_right_truncation< warning >( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "01006" ) {
                        throw privilege_not_revoked( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "01007" ) {
                        throw privilege_not_granted( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "01008" ) {
                        throw implicit_zero_bit_padding( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "0100C" ) {
                        throw dynamic_result_sets_returned( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "01P01" ) {
                        throw deprecated_feature( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     throw warning( error_message, sql_state, std::move( diagnostics ), location );

                  case '2':
                     if( sql_state == "02001" ) {
                        throw no_additional_dynamic_result_sets_returned( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     throw no_data( error_message, sql_state, std::move( diagnostics ), location );

                  case '3':
                     throw sql_statement_not_yet_complete( error_message, sql_state, std::move( diagnostics ), location );

                  case '8':
                     if( sql_state == "08001" ) {
                        throw sqlclient_unable_to_establish_sqlconnection( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "08003" ) {
                        throw connection_does_not_exist( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "08004" ) {
                        throw sqlserver_rejected_establishment_of_sqlconnection( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "08006" ) {
                        throw connection_failure( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "08007" ) {
                        throw transaction_resolution_unknown( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "08P01" ) {
                        throw protocol_violation( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     throw connection_exception( error_message, sql_state, std::move( diagnostics ), location );

                  case '9':
                     throw triggered_action_exception( error_message, sql_state, std::move( diagnostics ), location );

                  case 'A':
                     throw feature_not_supported( error_message, sql_state, std::move( diagnostics ), location );

                  case 'B':
                     throw invalid_transaction_initiation( error_message, sql_state, std::move( diagnostics ), location );

                  case 'F':
                     if( sql_state == "0F001" ) {
                        throw invalid_locator_specification( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     throw locator_exception( error_message, sql_state, std::move( diagnostics ), location );

                  case 'L':
                     if( sql_state == "0LP01" ) {
                        throw invalid_grant_operation( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     throw invalid_grantor( error_message, sql_state, std::move( diagnostics ), location );

                  case 'P':
                     throw invalid_role_specification( error_message, sql_state, std::move( diagnostics ), location );

                  case 'Z':
                     if( sql_state == "0Z002" ) {
                        throw stacked_diagnostics_accessed_without_active_handler( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     throw diagnostics_exception( error_message, sql_state, std::move( diagnostics ), location );

                  default:
                     throw sql_error( error_message, sql_state, std::move( diagnostics ), location );
               }

            case '1':
               switch( sql_state[ 1 ] ) {
                  case '0':
                     if( sql_state == "10608" ) {
                        throw invalid_argument_for_xquery( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     throw xquery_error( error_message, sql_state, std::move( diagnostics ), location );

                  default:
                     throw sql_error( error_message, sql_state, std::move( diagnostics ), location );
               }

            case '2':
               switch( sql_state[ 1 ] ) {
                  case '0':
                     throw case_not_found( error_message, sql_state, std::move( diagnostics ), location );

                  case '1':
                     throw cardinality_violation( error_message, sql_state, std::move( diagnostics ), location );

                  case '2':
                     if( sql_state == "2202E" ) {
                        throw array_subscript_error( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22021" ) {
                        throw character_not_in_repertoire( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22008" ) {
                        throw datetime_field_overflow( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22012" ) {
                        throw division_by_zero( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22005" ) {
                        throw error_in_assignment( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "2200B" ) {
                        throw escape_character_conflict( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22022" ) {
                        throw indicator_overflow( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22015" ) {
                        throw interval_field_overflow( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "2201E" ) {
                        throw invalid_argument_for_logarithm( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22014" ) {
                        throw invalid_argument_for_ntile_function( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22016" ) {
                        throw invalid_argument_for_nth_value_function( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "2201F" ) {
                        throw invalid_argument_for_power_function( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "2201G" ) {
                        throw invalid_argument_for_width_bucket_function( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22018" ) {
                        throw invalid_character_value_for_cast( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22007" ) {
                        throw invalid_datetime_format( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22019" ) {
                        throw invalid_escape_character( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "2200D" ) {
                        throw invalid_escape_octet( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22025" ) {
                        throw invalid_escape_sequence( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22P06" ) {
                        throw nonstandard_use_of_escape_character( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22P07" ) {
                        throw datum_version_mismatch( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22010" ) {
                        throw invalid_indicator_parameter_value( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22023" ) {
                        throw invalid_parameter_value( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22013" ) {
                        throw invalid_preceding_or_following_size( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "2201B" ) {
                        throw invalid_regular_expression( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "2201W" ) {
                        throw invalid_row_count_in_limit_clause( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "2201X" ) {
                        throw invalid_row_count_in_result_offset_clause( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "2202H" ) {
                        throw invalid_tablesample_argument( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "2202G" ) {
                        throw invalid_tablesample_repeat( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22009" ) {
                        throw invalid_time_zone_displacement_value( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "2200C" ) {
                        throw invalid_use_of_escape_character( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "2200G" ) {
                        throw most_specific_type_mismatch( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22004" ) {
                        throw null_value_not_allowed( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22002" ) {
                        throw null_value_no_indicator_parameter( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22003" ) {
                        throw numeric_value_out_of_range( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "2200H" ) {
                        throw sequence_generator_limit_exceeded( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22026" ) {
                        throw string_data_length_mismatch( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22001" ) {
                        throw string_data_right_truncation< data_exception >( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22011" ) {
                        throw substring_error( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22027" ) {
                        throw trim_error( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22024" ) {
                        throw unterminated_c_string( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "2200F" ) {
                        throw zero_length_character_string( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22P01" ) {
                        throw floating_point_exception( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22P02" ) {
                        throw invalid_text_representation( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22P03" ) {
                        throw invalid_binary_representation( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22P04" ) {
                        throw bad_copy_file_format( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22P05" ) {
                        throw untranslatable_character( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "2200L" ) {
                        throw not_an_xml_document( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "2200M" ) {
                        throw invalid_xml_document( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "2200N" ) {
                        throw invalid_xml_content( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "2200S" ) {
                        throw invalid_xml_comment( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "2200T" ) {
                        throw invalid_xml_processing_instruction( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22030" ) {
                        throw duplicate_json_object_key_value( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22031" ) {
                        throw invalid_argument_for_sql_json_datetime_function( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22032" ) {
                        throw invalid_json_text( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22033" ) {
                        throw invalid_sql_json_subscript( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22034" ) {
                        throw more_than_one_sql_json_item( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22035" ) {
                        throw no_sql_json_item( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22036" ) {
                        throw non_numeric_sql_json_item( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22037" ) {
                        throw non_unique_keys_in_a_json_object( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22038" ) {
                        throw singleton_sql_json_item_required( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "22039" ) {
                        throw sql_json_array_not_found( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "2203A" ) {
                        throw sql_json_member_not_found( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "2203B" ) {
                        throw sql_json_number_not_found( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "2203C" ) {
                        throw sql_json_object_not_found( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "2203D" ) {
                        throw too_many_json_array_elements( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "2203E" ) {
                        throw too_many_json_object_members( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "2203F" ) {
                        throw sql_json_scalar_required( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "2203G" ) {
                        throw sql_json_item_cannot_be_cast_to_target_type( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     throw data_exception( error_message, sql_state, std::move( diagnostics ), location );

                  case '3':
                     if( sql_state == "23001" ) {
                        throw restrict_violation( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "23502" ) {
                        throw not_null_violation( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "23503" ) {
                        throw foreign_key_violation( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "23505" ) {
                        throw unique_violation( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "23514" ) {
                        throw check_violation( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "23P01" ) {
                        throw exclusion_violation( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     throw integrity_constraint_violation( error_message, sql_state, std::move( diagnostics ), location );

                  case '4':
                     throw invalid_cursor_state( error_message, sql_state, std::move( diagnostics ), location );

                  case '5':
                     if( sql_state == "25001" ) {
                        throw active_sql_transaction( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "25002" ) {
                        throw branch_transaction_already_active( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "25008" ) {
                        throw held_cursor_requires_same_isolation_level( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "25003" ) {
                        throw inappropriate_access_mode_for_branch_transaction( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "25004" ) {
                        throw inappropriate_isolation_level_for_branch_transaction( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "25005" ) {
                        throw no_active_sql_transaction_for_branch_transaction( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "25006" ) {
                        throw read_only_sql_transaction( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "25007" ) {
                        throw schema_and_data_statement_mixing_not_supported( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "25P01" ) {
                        throw no_active_sql_transaction( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "25P02" ) {
                        throw in_failed_sql_transaction( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "25P03" ) {
                        throw idle_in_transaction_session_timeout( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "25P04" ) {
                        throw transaction_timeout( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     throw invalid_transaction_state( error_message, sql_state, std::move( diagnostics ), location );

                  case '6':
                     throw invalid_sql_statement_name( error_message, sql_state, std::move( diagnostics ), location );

                  case '7':
                     throw triggered_data_change_violation( error_message, sql_state, std::move( diagnostics ), location );

                  case '8':
                     if( sql_state == "28P01" ) {
                        throw invalid_password( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     throw invalid_authorization_specification( error_message, sql_state, std::move( diagnostics ), location );

                  case 'B':
                     if( sql_state == "2BP01" ) {
                        throw dependent_objects_still_exist( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     throw dependent_privilege_descriptors_still_exist( error_message, sql_state, std::move( diagnostics ), location );

                  case 'D':
                     throw invalid_transaction_termination( error_message, sql_state, std::move( diagnostics ), location );

                  case 'F':
                     if( sql_state == "2F002" ) {
                        throw modifying_sql_data_not_permitted< sql_routine_exception >( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "2F003" ) {
                        throw prohibited_sql_statement_attempted< sql_routine_exception >( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "2F004" ) {
                        throw reading_sql_data_not_permitted< sql_routine_exception >( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "2F005" ) {
                        throw function_executed_no_return_statement( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     throw sql_routine_exception( error_message, sql_state, std::move( diagnostics ), location );

                  default:
                     throw sql_error( error_message, sql_state, std::move( diagnostics ), location );
               }

            case '3':
               switch( sql_state[ 1 ] ) {
                  case '4':
                     throw invalid_cursor_name( error_message, sql_state, std::move( diagnostics ), location );

                  case '8':
                     if( sql_state == "38001" ) {
                        throw containing_sql_not_permitted( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "38002" ) {
                        throw modifying_sql_data_not_permitted< external_routine_exception >( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "38003" ) {
                        throw prohibited_sql_statement_attempted< external_routine_exception >( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "38004" ) {
                        throw reading_sql_data_not_permitted< external_routine_exception >( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     throw external_routine_exception( error_message, sql_state, std::move( diagnostics ), location );

                  case '9':
                     if( sql_state == "39001" ) {
                        throw invalid_sqlstate_returned( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "39004" ) {
                        throw external_null_value_not_allowed( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "39P01" ) {
                        throw trigger_protocol_violated( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "39P02" ) {
                        throw srf_protocol_violated( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "39P03" ) {
                        throw event_trigger_protocol_violated( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     throw external_routine_invocation_exception( error_message, sql_state, std::move( diagnostics ), location );

                  case 'B':
                     if( sql_state == "3B001" ) {
                        throw invalid_savepoint_specification( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     throw savepoint_exception( error_message, sql_state, std::move( diagnostics ), location );

                  case 'D':
                     throw invalid_catalog_name( error_message, sql_state, std::move( diagnostics ), location );

                  case 'F':
                     throw invalid_schema_name( error_message, sql_state, std::move( diagnostics ), location );

                  default:
                     throw sql_error( error_message, sql_state, std::move( diagnostics ), location );
               }

            case '4':
               switch( sql_state[ 1 ] ) {
                  case '0':
                     if( sql_state == "40001" ) {
                        throw serialization_failure( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "40002" ) {
                        throw transaction_integrity_constraint_violation( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "40003" ) {
                        throw statement_completion_unknown( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "40P01" ) {
                        throw deadlock_detected( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     throw transaction_rollback( error_message, sql_state, std::move( diagnostics ), location );

                  case '2':
                     if( sql_state == "42501" ) {
                        throw insufficient_privilege( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42601" ) {
                        throw syntax_error( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42602" ) {
                        throw invalid_name( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42611" ) {
                        throw invalid_column_definition( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42622" ) {
                        throw name_too_long( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42701" ) {
                        throw duplicate_column( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42702" ) {
                        throw ambiguous_column( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42703" ) {
                        throw undefined_column( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42704" ) {
                        throw undefined_object( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42710" ) {
                        throw duplicate_object( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42712" ) {
                        throw duplicate_alias( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42723" ) {
                        throw duplicate_function( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42725" ) {
                        throw ambiguous_function( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42803" ) {
                        throw grouping_error( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42804" ) {
                        throw datatype_mismatch( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42809" ) {
                        throw wrong_object_type( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42830" ) {
                        throw invalid_foreign_key( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42846" ) {
                        throw cannot_coerce( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42883" ) {
                        throw undefined_function( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "428C9" ) {
                        throw generated_always( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42939" ) {
                        throw reserved_name( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42P01" ) {
                        throw undefined_table( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42P02" ) {
                        throw undefined_parameter( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42P03" ) {
                        throw duplicate_cursor( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42P04" ) {
                        throw duplicate_database( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42P05" ) {
                        throw duplicate_prepared_statement( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42P06" ) {
                        throw duplicate_schema( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42P07" ) {
                        throw duplicate_table( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42P08" ) {
                        throw ambiguous_parameter( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42P09" ) {
                        throw ambiguous_alias( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42P10" ) {
                        throw invalid_column_reference( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42P11" ) {
                        throw invalid_cursor_definition( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42P12" ) {
                        throw invalid_database_definition( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42P13" ) {
                        throw invalid_function_definition( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42P14" ) {
                        throw invalid_prepared_statement_definition( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42P15" ) {
                        throw invalid_schema_definition( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42P16" ) {
                        throw invalid_table_definition( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42P17" ) {
                        throw invalid_object_definition( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42P18" ) {
                        throw indeterminate_datatype( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42P19" ) {
                        throw invalid_recursion( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42P20" ) {
                        throw windowing_error( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42P21" ) {
                        throw collation_mismatch( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "42P22" ) {
                        throw indeterminate_collation( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     throw syntax_error_or_access_rule_violation( error_message, sql_state, std::move( diagnostics ), location );

                  case '4':
                     throw with_check_option_violation( error_message, sql_state, std::move( diagnostics ), location );

                  default:
                     throw sql_error( error_message, sql_state, std::move( diagnostics ), location );
               }

            case '5':
               switch( sql_state[ 1 ] ) {
                  case '3':
                     if( sql_state == "53100" ) {
                        throw disk_full( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "53200" ) {
                        throw out_of_memory( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "53300" ) {
                        throw too_many_connections( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "53400" ) {
                        throw configuration_limit_exceeded( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     throw insufficient_resources( error_message, sql_state, std::move( diagnostics ), location );

                  case '4':
                     if( sql_state == "54001" ) {
                        throw statement_too_complex( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "54011" ) {
                        throw too_many_columns( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "54023" ) {
                        throw too_many_arguments( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     throw program_limit_exceeded( error_message, sql_state, std::move( diagnostics ), location );

                  case '5':
                     if( sql_state == "55006" ) {
                        throw object_in_use( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "55P02" ) {
                        throw cant_change_runtime_param( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "55P03" ) {
                        throw lock_not_available( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "55P04" ) {
                        throw unsafe_new_enum_value_usage( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     throw object_not_in_prerequisite_state( error_message, sql_state, std::move( diagnostics ), location );

                  case '7':
                     if( sql_state == "57014" ) {
                        throw query_canceled( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "57P01" ) {
                        throw admin_shutdown( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "57P02" ) {
                        throw crash_shutdown( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "57P03" ) {
                        throw cannot_connect_now( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "57P04" ) {
                        throw database_dropped( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "57P05" ) {
                        throw idle_session_timeout( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     throw operator_intervention( error_message, sql_state, std::move( diagnostics ), location );

                  case '8':
                     if( sql_state == "58030" ) {
                        throw io_error( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "58P01" ) {
                        throw undefined_file( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "58P02" ) {
                        throw duplicate_file( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "58P03" ) {
                        throw file_name_too_long( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     throw system_error( error_message, sql_state, std::move( diagnostics ), location );

                  default:
                     throw sql_error( error_message, sql_state, std::move( diagnostics ), location );
               }

            case '7':
               switch( sql_state[ 1 ] ) {
                  case '2':
                     throw snapshot_too_old( error_message, sql_state, std::move( diagnostics ), location );

                  default:
                     throw sql_error( error_message, sql_state, std::move( diagnostics ), location );
               }

            case 'F':
               switch( sql_state[ 1 ] ) {
                  case '0':
                     if( sql_state == "F0001" ) {
                        throw lock_file_exists( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     throw config_file_error( error_message, sql_state, std::move( diagnostics ), location );

                  default:
                     throw sql_error( error_message, sql_state, std::move( diagnostics ), location );
               }

            case 'H':
               switch( sql_state[ 1 ] ) {
                  case 'V':
                     if( sql_state == "HV001" ) {
                        throw fdw_out_of_memory( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "HV002" ) {
                        throw fdw_dynamic_parameter_value_needed( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "HV004" ) {
                        throw fdw_invalid_data_type( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "HV005" ) {
                        throw fdw_column_name_not_found( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "HV006" ) {
                        throw fdw_invalid_data_type_descriptors( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "HV007" ) {
                        throw fdw_invalid_column_name( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "HV008" ) {
                        throw fdw_invalid_column_number( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "HV009" ) {
                        throw fdw_invalid_use_of_null_pointer( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "HV00A" ) {
                        throw fdw_invalid_string_format( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "HV00B" ) {
                        throw fdw_invalid_handle( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "HV00C" ) {
                        throw fdw_invalid_option_index( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "HV00D" ) {
                        throw fdw_invalid_option_name( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "HV00J" ) {
                        throw fdw_option_name_not_found( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "HV00K" ) {
                        throw fdw_reply_handle( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "HV00L" ) {
                        throw fdw_unable_to_create_execution( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "HV00M" ) {
                        throw fdw_unable_to_create_reply( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "HV00N" ) {
                        throw fdw_unable_to_establish_connection( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "HV00P" ) {
                        throw fdw_no_schemas( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "HV00Q" ) {
                        throw fdw_schema_not_found( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "HV00R" ) {
                        throw fdw_table_not_found( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "HV010" ) {
                        throw fdw_function_sequence_error( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "HV014" ) {
                        throw fdw_too_many_handles( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "HV021" ) {
                        throw fdw_inconsistent_descriptor_information( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "HV024" ) {
                        throw fdw_invalid_attribute_value( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "HV090" ) {
                        throw fdw_invalid_string_length_or_buffer_length( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "HV091" ) {
                        throw fdw_invalid_descriptor_field_identifier( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     throw fdw_error( error_message, sql_state, std::move( diagnostics ), location );

                  default:
                     throw sql_error( error_message, sql_state, std::move( diagnostics ), location );
               }

            case 'P':
               switch( sql_state[ 1 ] ) {
                  case '0':
                     if( sql_state == "P0001" ) {
                        throw raise_exception( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "P0002" ) {
                        throw no_data_found( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "P0003" ) {
                        throw too_many_rows( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "P0004" ) {
                        throw assert_failure( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     throw plpgsql_error( error_message, sql_state, std::move( diagnostics ), location );

                  default:
                     throw sql_error( error_message, sql_state, std::move( diagnostics ), location );
               }

            case 'X':
               switch( sql_state[ 1 ] ) {
                  case 'X':
                     if( sql_state == "XX001" ) {
                        throw data_corrupted( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     if( sql_state == "XX002" ) {
                        throw index_corrupted( error_message, sql_state, std::move( diagnostics ), location );
                     }
                     throw internal_error( error_message, sql_state, std::move( diagnostics ), location );

                  default:
                     throw sql_error( error_message, sql_state, std::move( diagnostics ), location );
               }

            default:
               throw sql_error( error_message, sql_state, std::move( diagnostics ), location );
         }
         // LCOV_EXCL_STOP
      }

   }  // namespace

   void throw_sqlstate( const PGresult* pgresult, const std::source_location location )
   {
      const char* error_message = PQresultErrorMessage( pgresult );
      const char* sql_state = PQresultErrorField( pgresult, PG_DIAG_SQLSTATE );
      if( !sql_state || !is_valid_sqlstate( sql_state ) ) {
         throw pq::error( error_message, location );
      }
      dispatch_sqlstate( error_message, sql_state, extract_diagnostics( pgresult ), location );
   }

   void throw_sqlstate( const char* error_message, const std::string_view sql_state, sql_diagnostics diagnostics, const std::source_location location )
   {
      if( !is_valid_sqlstate( sql_state ) ) {
         throw pq::error( error_message, location );
      }
      dispatch_sqlstate( error_message, sql_state, std::move( diagnostics ), location );
   }

}  // namespace tao::pq::internal
